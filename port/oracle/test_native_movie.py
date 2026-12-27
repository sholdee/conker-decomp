import hashlib
import json
import os
import runpy
import socket
import subprocess
import sys
from types import SimpleNamespace
import threading
from unittest.mock import Mock, patch
import tempfile
import unittest
from pathlib import Path

import native_movie
from live_movie import canonical_json, sha256


class NativeMovieTest(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.directory = Path(work.name)
        self.movie = self.directory / "native-movie.json"
        self.seed = bytes(range(256)) * 8
        self.final = self.seed[::-1]
        (self.directory / "start.eep").write_bytes(self.seed)
        self.pads = [[0, 0, 0], [0x8000, -80, 80], [0, 0, 0]]
        state = dict(level=12, checkpoint_spawn=5, frontend=0, cutscene=0, player=[1.0, 2.0, 3.0])
        # A one-controller movie of version 6 (the version 7 movies have their own tests below).
        native_movie.save_session(self.directory, "a" * 64, self.pads, [state] * 3,
                                  dict(pad_count=3, state=state), self.final, self.seed,
                                  version=native_movie.AUDIO_VERSION)

    def test_complete_record(self):
        movie = native_movie.load_session(self.directory)
        self.assertEqual(movie["samples"], self.pads)
        self.assertEqual(movie["seed_sha256"], sha256(self.seed))
        self.assertEqual(movie["final_sha256"], sha256(self.final))
        self.assertEqual(movie["endpoint"]["pad_count"], 3)

    def test_schema_even_when_digest_is_recomputed(self):
        original = self.movie.read_bytes()
        cases = [(("version",), True), (("surplus",), 3), (("parent_movie_sha256",), "x"),
                 (("parent_movie_sha256",), None), (("seed_sha256",), "f" * 63),
                 (("samples", 0, 1), True), (("states", 0, "level"), True),
                 (("states", 0, "level"), 69), (("states", 0, "frontend"), 12),
                 (("states", 0, "cutscene"), 3), (("states", 0, "checkpoint_spawn"), 256),
                 (("states", 0, "player"), [0, 0]), (("states", 0, "player"), [0, True, 0]),
                 (("endpoint", "state", "player"), [0, 1e100, 0]),
                 (("endpoint", "state"), {}), (("endpoint", "pad_count"), True),
                 (("endpoint", "extra"), 1)]
        for keys, value in cases:
            with self.subTest(keys=keys, value=value):
                m = json.loads(original)
                target = m
                for key in keys[:-1]:
                    target = target[key]
                target[keys[-1]] = value
                del m["movie_sha256"]
                m["movie_sha256"] = sha256(canonical_json(m))
                self.movie.write_bytes(canonical_json(m))
                with self.assertRaises(ValueError):
                    native_movie.load_session(self.directory)
        self.movie.write_bytes(original.replace(b'"pad_count":3', b'"pad_count":0,"pad_count":3'))
        with self.assertRaisesRegex(ValueError, "duplicate"):
            native_movie.load_session(self.directory)

    def test_a_player_save_is_a_start_without_proof(self):
        seed = self.directory / "start.eep"
        self.assertNotEqual(seed.read_bytes(), b"\xff" * 2048)
        with self.assertRaisesRegex(ValueError, "without a parent requires the blank EEPROM"):
            native_movie.RecordJournal(self.directory, None, seed.read_bytes())
        movie = json.loads(self.movie.read_bytes())
        movie["parent_movie_sha256"] = native_movie.PLAYER_SAVE
        del movie["movie_sha256"]
        movie["movie_sha256"] = sha256(canonical_json(movie))
        self.movie.write_bytes(canonical_json(movie))
        self.assertEqual(native_movie.load_session(self.directory)["parent_movie_sha256"], "player-save")
        import play_movie
        rom, out = self.directory / "rom", self.directory / "out"
        rom.write_bytes(b"test ROM")
        args = SimpleNamespace(command="from-native", session=self.directory, reference=self.directory, rom=rom,
                               m64p=self.directory, capture_av=False, out=out, frames=1)
        with patch.object(play_movie.route, "US_SHA1", hashlib.sha1(b"test ROM").hexdigest()), \
                patch.object(play_movie.route, "check_archive"), \
                patch.object(play_movie, "private_output", side_effect=lambda path: path), \
                self.assertRaisesRegex(ValueError, "player's save"):
            play_movie.run(args)
        self.assertFalse(out.exists())

    def wide(self, directory, view, pads=((0x8000, -80, 80),), version=native_movie.AUDIO_VERSION, boot_ports=1,
             paks=0):
        seed = b"\xff" * 2048
        state = dict(level=12, checkpoint_spawn=5, frontend=0, cutscene=0, player=[1.0, 2.0, 3.0])
        (directory / "start.eep").write_bytes(seed)
        pads = [[None if port is None else list(port) for port in pad] if version >= native_movie.PORTS_VERSION
                else list(pad) for pad in pads]
        with native_movie.RecordJournal(directory, None, seed) as journal:
            journal.view, journal.version, journal.boot_ports, journal.paks = view, version, boot_ports, paks
            journal.boundary(state, None)
            for pad in pads:
                journal.boundary(state, pad)
        native_movie.save_session(directory, None, pads, [state] * len(pads),
                                  dict(pad_count=len(pads), state=state), bytes(2048), seed, view, version,
                                  boot_ports=boot_ports, paks=paks)

    def test_original_view_keeps_the_version_1_bytes(self):
        # The digests come from the launcher before movies could store a view.
        with tempfile.TemporaryDirectory() as work:
            directory = Path(work)
            self.wide(directory, native_movie.wide_view((292, 216)), version=1)
            for name, digest in (
                    ("native-partial.jsonl", "49926478ea0355fc1f9a0524254c60a54ed8ae48b373aba0157f178d0fb5adeb"),
                    ("native-movie.json", "6a4a4bb6324530e3241b404076d29919ad5a6946eaa86106fc3339f3397caf75")):
                self.assertEqual(sha256((directory / name).read_bytes()), digest, name)
            self.assertNotIn("view_aspect", native_movie.load_session(directory))
            self.assertNotIn("view_aspect", native_movie.load_prefix(directory))

    def test_wide_view_is_stored_exactly(self):
        for view in ((146, 81), (73, 45), (65535, 40000), (1168, 657), (65481, 36347), (16, 9), (1280, 800), (293, 216)):
            for version in (2, native_movie.SONG_START_VERSION):
                with self.subTest(view=view, version=version), tempfile.TemporaryDirectory() as work:
                    directory = Path(work)
                    self.wide(directory, native_movie.wide_view(view), version=version)
                    for movie in (native_movie.load_session(directory), native_movie.load_prefix(directory)):
                        self.assertEqual((movie["version"], movie["view_aspect"]), (version, list(view)))

    def test_versions(self):
        """Version 3 (the free-play music repair) has the view of a 4:3 or a wide game. Versions 1 and 2 keep their
        meaning, and a recovery keeps the version of its journal. Version 6 adds the audio inputs, and version 7 the
        four ports. Versions 4 and 5 were never written by a player build, and no reader takes them."""
        self.assertEqual(native_movie.CURRENT_VERSION, native_movie.PORTS_VERSION)
        self.assertEqual(native_movie.load_session(self.directory)["version"], native_movie.AUDIO_VERSION)
        for version, view in ((1, None), (2, [16, 9]), (3, None), (3, [16, 9]), (6, None), (6, [16, 9]), (7, None),
                              (7, [16, 9])):
            with self.subTest(version=version, view=view), tempfile.TemporaryDirectory() as work:
                directory = Path(work)
                pads = ((((0x8000, -80, 80), None, None, None),) if version >= native_movie.PORTS_VERSION
                        else ((0x8000, -80, 80),))
                self.wide(directory, view, pads, version=version)
                for movie in (native_movie.load_session(directory), native_movie.load_prefix(directory)):
                    self.assertEqual((movie["version"], movie.get("view_aspect")), (version, view))
        # The game's constant is the same number.
        source = (Path(native_movie.__file__).resolve().parents[1] / "src/replay/oracleseq.c").read_text()
        self.assertIn(f"SONG_START_VERSION = {native_movie.SONG_START_VERSION},", source)
        header = (Path(native_movie.__file__).resolve().parents[1] / "include/port/oracle.h").read_text()
        self.assertIn(f"#define PORT_AUDIO_VERSION {native_movie.AUDIO_VERSION}\n", header)

    def test_one_limit_of_device_changes(self):
        """The most device changes between two pad reads is one constant of the game, PORT_DEVICE_CHANGES_MAX in
        port/include/port/oracle.h: cont.c sizes its buffers with the count that sp.c fills. The readers have the same
        number."""
        port = Path(native_movie.__file__).resolve().parents[1]
        header = (port / "include/port/oracle.h").read_text()
        self.assertIn(f"#define PORT_DEVICE_CHANGES_MAX {native_movie.DEVICE_CHANGES_MAX}\n", header)
        for name in ("src/platform/cont.c", "src/platform/sp.c"):
            source = (port / name).read_text()
            self.assertIn("PORT_DEVICE_CHANGES_MAX", source, name)
            self.assertNotIn(str(native_movie.DEVICE_CHANGES_MAX), source, name)
        launcher = (port / "launcher/include/launcher/movie.h").read_text()
        self.assertIn(f"DEVICE_CHANGES_MAX = {native_movie.DEVICE_CHANGES_MAX};", launcher)

    def test_audio_fields_of_version_6(self):
        """Version 6 has "audio" and "device", the [read, ordinal] pairs of the device changes. Older versions refuse
        both, so an old launcher's movie never gains them."""
        good = json.loads(self.movie.read_bytes())
        del good["movie_sha256"]
        self.assertEqual((good["version"], good["audio"], good["device"]), (6, False, []))
        accepted = (dict(audio=True), *(dict(audio=True, device=device) for device in (
            [[1, 0]], [[3, 5], [3, 9]], [[1, 4], [2, 5], [3, (1 << 32) - 1]])))
        refused = (dict(audio=None), dict(audio=1), dict(device=None), dict(device={}),
                   dict(device=[[1, 0]]),  # no audio path, so the game reports no change
                   *(dict(audio=True, device=device) for device in (
                       [[1]], [[1, 2, 3]], [[4, 1]], [[-1, 1]], [[1, -1]], [[1, 1 << 32]], [[1, 5], [1, 5]],
                       [[1, 5], [2, 4]], [[2, 5], [1, 6]], [[1, True]], [[1.0, 1]],
                       [[0, 1]])),  # the game's byte is 0 until the first read
                   dict(version=3), dict(version=3, audio=False, device=[]))
        for change, error in [(c, None) for c in accepted] + [(c, "audio|device|fields|version") for c in refused]:
            with self.subTest(change=change):
                movie = good | change
                if change.get("version") == 3 and "audio" not in change:
                    del movie["audio"]
                movie["movie_sha256"] = sha256(canonical_json(movie))
                self.movie.write_bytes(canonical_json(movie))
                if error is None:
                    self.assertEqual(native_movie.load_session(self.directory)["device"], movie["device"])
                else:
                    with self.assertRaisesRegex(ValueError, error):
                        native_movie.load_session(self.directory)
        movie = dict(good)
        del movie["audio"], movie["device"]
        movie["movie_sha256"] = sha256(canonical_json(movie))
        self.movie.write_bytes(canonical_json(movie))
        with self.assertRaisesRegex(ValueError, "audio"):
            native_movie.load_session(self.directory)

    def test_journal_keeps_the_device_changes(self):
        seed = b"\xff" * 2048
        state = dict(level=12, checkpoint_spawn=5, frontend=0, cutscene=0, player=[1.0, 2.0, 3.0])
        with tempfile.TemporaryDirectory() as work:
            directory = Path(work)
            (directory / "start.eep").write_bytes(seed)
            with native_movie.RecordJournal(directory, None, seed) as journal:
                journal.audio, journal.version = True, native_movie.AUDIO_VERSION  # one pad a sample
                journal.boundary(state, None)
                journal.boundary(state, [0, 0, 0], [3, 8])
                journal.boundary(state, [0, 0, 0])
                journal.boundary(state, [0, 0, 0], [9])
                for changes in ([9], [2], [10, 10], [-1], [1 << 32], [True]):
                    with self.subTest(changes=changes), self.assertRaisesRegex(ValueError, "device"):
                        journal.boundary(state, [0, 0, 0], changes)
            # No change at the first read: the game's byte is 0 until then.
            with tempfile.TemporaryDirectory() as other:
                (Path(other) / "start.eep").write_bytes(seed)
                with native_movie.RecordJournal(Path(other), None, seed) as refusing:
                    refusing.audio, refusing.version = True, native_movie.AUDIO_VERSION
                    with self.assertRaisesRegex(ValueError, "device"):
                        refusing.boundary(state, None, [3])
            # No change without the audio path either.
            with tempfile.TemporaryDirectory() as other:
                (Path(other) / "start.eep").write_bytes(seed)
                with native_movie.RecordJournal(Path(other), None, seed) as refusing:
                    refusing.version = native_movie.AUDIO_VERSION
                    refusing.boundary(state, None)
                    with self.assertRaisesRegex(ValueError, "device"):
                        refusing.boundary(state, [0, 0, 0], [3])
            rows = (directory / native_movie.JOURNAL_NAME).read_bytes().splitlines(keepends=True)
            self.assertEqual(rows[2], b'{"device":[3,8],"pad_count":1,"previous_pad":[0,0,0],"state":{"checkpoint_spawn":5,'
                                      b'"cutscene":0,"frontend":0,"level":12,"player":[1.0,2.0,3.0]}}\n')
            prefix = native_movie.load_prefix(directory)
            self.assertEqual((prefix["audio"], prefix["device"]), (True, [[1, 3], [1, 8], [3, 9]]))
            # Each row's changes come after the last ones; an old journal has none.
            path = directory / native_movie.JOURNAL_NAME
            for bad in (rows[:4] + [rows[4].replace(b'"device":[9]', b'"device":[8]')],
                        [rows[0], rows[1].replace(b"{", b'{"device":[1],', 1)],
                        rows[:2] + [rows[2].replace(b'"device":[3,8]', b'"device":[]')],
                        rows[:2] + [rows[2].replace(b'"device":[3,8]', b'"device":[8,3]')]):
                with self.subTest(bad=bad[-1]):
                    path.write_bytes(b"".join(bad))
                    with self.assertRaisesRegex(ValueError, "device|boundary"):
                        native_movie.load_prefix(directory)
            identity = json.loads(rows[0])["identity"]
            for field, value in (("version", 3), ("audio", None), ("audio", False)):
                with self.subTest(field=field, value=value):
                    changed = dict(identity)
                    if value is None:
                        del changed[field]
                    else:
                        changed[field] = value
                    header = canonical_json(dict(identity=changed, sha256=sha256(canonical_json(changed))))
                    path.write_bytes(header + b"".join(rows[1:]))
                    with self.assertRaisesRegex(ValueError, "audio|boundary"):
                        native_movie.load_prefix(directory)
            with tempfile.TemporaryDirectory() as old:
                old = Path(old)
                (old / "start.eep").write_bytes(seed)
                with native_movie.RecordJournal(old, None, seed) as journal:
                    journal.version = 3
                    journal.boundary(state, None)
                    with self.assertRaisesRegex(ValueError, "device"):
                        journal.boundary(state, [0, 0, 0], [1])

    def test_invalid_view(self):
        good = json.loads(self.movie.read_bytes())
        del good["movie_sha256"]
        for change in (dict(version=1, view_aspect=[16, 9]), dict(version=2), dict(version=0),
                       dict(version=4), dict(version=4, view_aspect=[16, 9]), dict(version=5),
                       dict(version=5, view_aspect=[16, 9]), dict(version=9), dict(version=True),
                       *(dict(version=version, view_aspect=view) for version in (2, 3) for view in
                         (None, "16:9", [16], [16, 9, 1], [16.0, 9], [True, 1], [0, 9], [-16, -9], [292, 216],
                          [4, 3], [292, 162], [21, 9], [1 << 20, 600000], [1803, 1000], [65536, 40000]))):
            with self.subTest(change=change):
                movie = good | change
                movie["movie_sha256"] = sha256(canonical_json(movie))
                self.movie.write_bytes(canonical_json(movie))
                with self.assertRaisesRegex(ValueError, "version|view_aspect"):
                    native_movie.load_session(self.directory)

    def test_original_game_refuses_a_wide_movie(self):
        import play_movie

        with tempfile.TemporaryDirectory() as work:
            directory = Path(work)
            self.wide(directory, [16, 9])
            rom = directory / "rom"
            rom.write_bytes(b"test ROM")
            args = SimpleNamespace(command="from-native", session=directory, reference=directory, rom=rom,
                                   m64p=directory, capture_av=False, out=directory / "out", frames=1)
            with patch.object(play_movie.route, "US_SHA1", hashlib.sha1(b"test ROM").hexdigest()), \
                    patch.object(play_movie.route, "check_archive"), \
                    patch.object(play_movie, "private_output", side_effect=lambda path: path), \
                    self.assertRaisesRegex(ValueError, "widescreen"):
                play_movie.run(args)
            self.assertFalse((directory / "out").exists())

    FOUR = (((0x8000, -80, 80), None, (0x1000, 0, 0), (0, 0, 0)),
            ((0, 0, 0), (0x0020, 5, -5), None, None),
            (None, None, None, (0xff3f, 80, -80)))

    def test_four_controllers(self):
        """Version 7: the boot mask and four ports a sample, None for a port that does not answer. The game behaves
        as in version 6, which the version number keeps: the music repair tests port_movieVersion() >= 3, and the
        audio inputs port_movieVersion() >= 6."""
        self.assertEqual(native_movie.CURRENT_VERSION, native_movie.PORTS_VERSION)
        self.assertEqual(native_movie.PORTS_VERSION, 7)
        source = (Path(native_movie.__file__).resolve().parents[1] / "src/replay/oracleseq.c").read_text()
        self.assertIn("port_movieVersion() >= SONG_START_VERSION", source)
        for view, boot in ((None, 1), ([16, 9], 0xF), (None, 0xB)):
            with self.subTest(view=view, boot=boot), tempfile.TemporaryDirectory() as work:
                directory = Path(work)
                self.wide(directory, view, self.FOUR, native_movie.PORTS_VERSION, boot)
                want = [[None if port is None else list(port) for port in pad] for pad in self.FOUR]
                for movie in (native_movie.load_session(directory), native_movie.load_prefix(directory)):
                    self.assertEqual((movie["version"], movie.get("view_aspect"), movie["boot_ports"]),
                                     (7, view, boot))
                    self.assertEqual(movie["samples"], want)

    LOOK = dict(revision=native_movie.LOOK_REVISION, features=3, percent=[100, -100, 250, 10, -400])

    def look_movie(self, directory, samples):
        seed = b"\xff" * 2048
        state = dict(level=12, checkpoint_spawn=5, frontend=0, cutscene=0, player=[1.0, 2.0, 3.0],
                     view=[1.0, 2.0, 3.0, 0.0, 0.0, 1.0])
        (directory / "start.eep").write_bytes(seed)
        with native_movie.RecordJournal(directory, None, seed) as journal:
            journal.version, journal.look = native_movie.LOOK_VERSION, self.LOOK
            journal.boundary(state, None)
            for pads in samples:
                journal.boundary(state, pads)
        native_movie.save_session(directory, None, samples, [state] * len(samples),
                                  dict(pad_count=len(samples), state=state), bytes(2048), seed,
                                  version=native_movie.LOOK_VERSION, look=self.LOOK)

    def test_look_input(self):
        """Version 8 is version 7 with the input of the modern controls. A recording without one keeps version 7."""
        self.assertEqual((native_movie.CURRENT_VERSION, native_movie.LOOK_VERSION), (7, 8))
        stick, still = [80, -80, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0], [0] * 12
        pad = [1, 0, 0]
        samples = [[pad, None, None, None, None], [pad, None, None, None, stick + [-32767, 5]],
                   [pad, None, None, None, still + [0, 1, 50, 50, -400, 400, 10]]]
        with tempfile.TemporaryDirectory() as work:
            directory = Path(work)
            self.look_movie(directory, samples)
            for movie in (native_movie.load_session(directory), native_movie.load_prefix(directory)):
                self.assertEqual((movie["version"], movie["look"], movie["samples"]), (8, self.LOOK, samples))
                with self.assertRaisesRegex(ValueError, "look input"):
                    native_movie.port1_samples(movie)
            good = json.loads((directory / "native-movie.json").read_bytes())
            del good["movie_sha256"]
            entries = [still + [0, 0], stick + [0], stick + [0, 32768], stick + [0, 0, 9, 100, 100, 100, 100],
                       stick + [0, 0, 100, 100, 100, 100],
                       [81] + stick[1:] + [0, 0], [0, 0, 2] + still[3:] + [0, 0], [0, 0, 0, 1] + still[4:] + [0, 0],
                       stick + [0, True]]
            changes = [dict(samples=[samples[0], [*samples[1][:4], entry], samples[2]]) for entry in entries]
            changes += [dict(samples=[samples[0][:4], *samples[1:]]), dict(version=7),
                        dict(states=[{k: v for k, v in good["states"][0].items() if k != "view"}, *good["states"][1:]])]
            changes += [dict(look=look) for look in (None, self.LOOK | dict(revision=0), self.LOOK | dict(features=0),
                                                     self.LOOK | dict(features=4), self.LOOK | dict(percent=[100] * 4),
                                                     self.LOOK | dict(percent=[100, 100, 100, 100, 401]))]
            # Another revision of the rules: the text names it.
            for revision in (1, native_movie.LOOK_REVISION - 1, native_movie.LOOK_REVISION + 1):
                movie = good | dict(look=self.LOOK | dict(revision=revision))
                movie["movie_sha256"] = native_movie.sha256(native_movie.canonical_json(movie))
                (directory / "native-movie.json").write_bytes(native_movie.canonical_json(movie))
                with self.assertRaisesRegex(ValueError, f"has revision {revision} of the modern controls.* only revision "
                                                        f"{native_movie.LOOK_REVISION}"):
                    native_movie.load_session(directory)
            for change in changes:
                with self.subTest(change=change):
                    movie = good | change
                    movie["movie_sha256"] = sha256(canonical_json(movie))
                    (directory / "native-movie.json").write_bytes(canonical_json(movie))
                    with self.assertRaisesRegex(ValueError, "look|state fields|four ports"):
                        native_movie.load_session(directory)

    def test_rumble_paks(self):
        """Version 7 has the pak mask with its ports: a bit for each port whose controller has a Rumble Pak
        (PORT_LIVE_PAKS in port/src/platform/cont.c), inside boot_ports. 0 is no pak. The game behaves as in version 6 without a
        pak."""
        self.assertEqual(native_movie.CURRENT_VERSION, native_movie.PAKS_VERSION)
        self.assertEqual(native_movie.PAKS_VERSION, 7)
        for view, boot, paks in ((None, 1, 0), ([16, 9], 0xF, 0x5), (None, 0xB, 0xB), (None, 1, 1)):
            with self.subTest(view=view, boot=boot, paks=paks), tempfile.TemporaryDirectory() as work:
                directory = Path(work)
                self.wide(directory, view, self.FOUR, native_movie.PAKS_VERSION, boot, paks)
                for movie in (native_movie.load_session(directory), native_movie.load_prefix(directory)):
                    self.assertEqual((movie["version"], movie.get("view_aspect"), movie["boot_ports"], movie["paks"]),
                                     (7, view, boot, paks))
        # A version 6 movie has one controller and no pak: it replays without one, as it was recorded. It takes no
        # paks and no boot_ports.
        with tempfile.TemporaryDirectory() as work:
            directory = Path(work)
            self.wide(directory, None, version=native_movie.AUDIO_VERSION)
            movie = native_movie.load_session(directory)
            self.assertNotIn("paks", movie)
            self.assertNotIn("boot_ports", movie)
            self.assertEqual(native_movie.movie_paks(movie), 0)
            path = directory / "native-movie.json"
            good = json.loads(path.read_bytes())
            del good["movie_sha256"]
            for change in (dict(paks=0), dict(paks=1), dict(boot_ports=1)):
                with self.subTest(change=change):
                    old = good | change
                    old["movie_sha256"] = sha256(canonical_json(old))
                    path.write_bytes(canonical_json(old))
                    with self.assertRaisesRegex(ValueError, "paks|boot_ports"):
                        native_movie.load_session(directory)
        with tempfile.TemporaryDirectory() as work:
            directory = Path(work)
            self.wide(directory, None, self.FOUR, native_movie.PAKS_VERSION, 0xB, 0x3)
            path = directory / "native-movie.json"
            good = json.loads(path.read_bytes())
            del good["movie_sha256"]
            for change in (dict(paks=4), dict(paks=16), dict(paks=-1), dict(paks=True), dict(paks="3"),
                           dict(paks=None), dict(boot_ports=1)):
                with self.subTest(change=change):
                    movie = good | change
                    movie["movie_sha256"] = sha256(canonical_json(movie))
                    path.write_bytes(canonical_json(movie))
                    with self.assertRaisesRegex(ValueError, "paks"):
                        native_movie.load_session(directory)
            movie = dict(good)
            del movie["paks"]
            movie["movie_sha256"] = sha256(canonical_json(movie))
            path.write_bytes(canonical_json(movie))
            with self.assertRaisesRegex(ValueError, "paks"):
                native_movie.load_session(directory)
        # The original's bridge has no pak: a movie with one does not go to it.
        self.assertEqual(native_movie.port1_samples(dict(version=7, boot_ports=1, paks=0,
                                                         samples=[[[1, 2, 3], None, None, None]])), [[1, 2, 3]])
        with self.assertRaisesRegex(ValueError, "Rumble Pak"):
            native_movie.port1_samples(dict(version=7, boot_ports=1, paks=1, samples=[[[1, 2, 3], None, None, None]]))

    def test_four_controller_words(self):
        self.assertEqual(native_movie.pad_words([[0x8000, -80, 80], None, [0, 1, -1], None], 7),
                         [0x8000B050, 0xFFFFFFFF, 0x000001FF, 0xFFFFFFFF])
        # Before version 7: port 1's word alone, as the old launcher sent it.
        self.assertEqual(native_movie.pad_words([0x8000, -80, 80], 3), [0x8000B050])
        self.assertEqual(native_movie.port_pads([1, 2, 3], 1), [[1, 2, 3], None, None, None])

    def test_invalid_four_controller_movies(self):
        with tempfile.TemporaryDirectory() as work:
            directory = Path(work)
            self.wide(directory, None, self.FOUR, native_movie.PORTS_VERSION, 0xF)
            path = directory / "native-movie.json"
            good = json.loads(path.read_bytes())
            del good["movie_sha256"]
            cases = [dict(boot_ports=0), dict(boot_ports=2), dict(boot_ports=16), dict(boot_ports=True),
                     dict(boot_ports="15"), dict(boot_ports=None), dict(version=3),
                     dict(samples=[[[0, 0, 0], None, None]] * 3),
                     dict(samples=[[0, 0, 0]] * 3),
                     dict(samples=[[[0, 0, 0], None, None, None, None]] * 3),
                     dict(samples=[[[0x40, 0, 0], None, None, None]] * 3),
                     dict(samples=[[[0, 81, 0], None, None, None]] * 3),
                     dict(samples=[[0, None, None, None]] * 3),
                     dict(samples=[[[0, 0], None, None, None]] * 3)]
            for change in cases:
                with self.subTest(change=change):
                    movie = good | change
                    movie["movie_sha256"] = sha256(canonical_json(movie))
                    path.write_bytes(canonical_json(movie))
                    with self.assertRaises(ValueError):
                        native_movie.load_session(directory)
            # Without boot_ports: refused as a version 7 movie.
            movie = dict(good)
            del movie["boot_ports"]
            movie["movie_sha256"] = sha256(canonical_json(movie))
            path.write_bytes(canonical_json(movie))
            with self.assertRaisesRegex(ValueError, "boot_ports"):
                native_movie.load_session(directory)
            # boot_ports in an older movie is refused.
            old = json.loads(self.movie.read_bytes())
            del old["movie_sha256"]
            old["boot_ports"] = 1
            old["movie_sha256"] = sha256(canonical_json(old))
            self.movie.write_bytes(canonical_json(old))
            with self.assertRaisesRegex(ValueError, "boot_ports"):
                native_movie.load_session(self.directory)

    def test_original_bridge_takes_port_1(self):
        movie = dict(version=7, boot_ports=1, paks=0, samples=[[[1, 2, 3], None, None, None]])
        self.assertEqual(native_movie.port1_samples(movie), [[1, 2, 3]])
        self.assertEqual(native_movie.port1_samples(dict(version=3, samples=[[1, 2, 3]])), [[1, 2, 3]])
        for movie in (dict(version=7, boot_ports=3, paks=0, samples=[[[1, 2, 3], None, None, None]]),
                      dict(version=7, boot_ports=1, paks=0, samples=[[[1, 2, 3], [0, 0, 0], None, None]]),
                      dict(version=7, boot_ports=1, paks=0, samples=[[None, None, None, None]])):
            with self.subTest(movie=movie), self.assertRaisesRegex(ValueError, "more than one controller"):
                native_movie.port1_samples(movie)

    def test_cannot_publish_changed_seed(self):
        original = native_movie.load_session(self.directory)
        self.movie.unlink()
        (self.directory / "start.eep").write_bytes(self.final)
        with self.assertRaisesRegex(ValueError, "start.eep"):
            native_movie.save_session(self.directory, original["parent_movie_sha256"], self.pads,
                                      original["states"], original["endpoint"], self.final, self.seed,
                                      version=native_movie.SONG_START_VERSION)
        self.assertFalse(self.movie.exists())

    def test_changed_pad(self):
        movie = json.loads(self.movie.read_bytes())
        movie["samples"][1][0] = 0
        self.movie.write_bytes(canonical_json(movie))
        with self.assertRaisesRegex(ValueError, "movie digest"):
            native_movie.load_session(self.directory)

    def test_truncated_endpoint(self):
        movie = json.loads(self.movie.read_bytes())
        del movie["movie_sha256"]
        movie["samples"].pop()
        movie["movie_sha256"] = sha256(canonical_json(movie))
        self.movie.write_bytes(canonical_json(movie))
        with self.assertRaisesRegex(ValueError, "pad count"):
            native_movie.load_session(self.directory)

    def test_seed_and_final_integrity(self):
        for name, data in [("start.eep", self.seed), ("final.eep", self.final)]:
            with self.subTest(name=name):
                path = self.directory / name
                path.write_bytes(data[:-1])
                with self.assertRaisesRegex(ValueError, name):
                    native_movie.load_session(self.directory)
                path.write_bytes(data)


class MovieTransportTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.play = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/play"))

    def test_legacy_run_namespace_can_play_without_recovery_options(self):
        run = self.play["run"]
        with tempfile.TemporaryDirectory() as work:
            rom = Path(work) / "rom.z64"
            rom.write_bytes(b"test ROM")
            args = SimpleNamespace(controllers=False, controller=None, renderer="software", rom=rom,
                                   virtual=None, fast=True, trace=False, frames=1, audio=False,
                                   record=None, replay=None, from_session=None, stop_after_pads=None)
            renderer = Mock()
            renderer.poll.return_value = renderer.wait.return_value = 0
            game = Mock()
            game.poll.return_value = game.wait.return_value = 0
            processes = Mock(Popen=Mock(side_effect=[renderer, game]))
            with patch.dict(run.__globals__, NATIVE=Path(sys.executable), Xbox=Mock(),
                            US_SHA1=hashlib.sha1(rom.read_bytes()).hexdigest(), subprocess=processes):
                self.assertEqual(run(args), 0)
            self.assertEqual(processes.Popen.call_count, 2)
            # Without --window (and in a namespace from before it), the window helper starts fullscreen.
            self.assertEqual(processes.Popen.call_args_list[0].kwargs["env"]["CONKER_FULLSCREEN"], "1")

    def test_window_option_reaches_the_window_helper(self):
        run = self.play["run"]
        with tempfile.TemporaryDirectory() as work:
            rom = Path(work) / "rom.z64"
            rom.write_bytes(b"test ROM")
            args = SimpleNamespace(controllers=False, controller=None, renderer="software", rom=rom,
                                   virtual=None, fast=True, trace=False, frames=1, audio=False, window=True,
                                   record=None, replay=None, from_session=None, stop_after_pads=None)
            renderer = Mock()
            renderer.poll.return_value = renderer.wait.return_value = 0
            game = Mock()
            game.poll.return_value = game.wait.return_value = 0
            processes = Mock(Popen=Mock(side_effect=[renderer, game]))
            with patch.dict(run.__globals__, NATIVE=Path(sys.executable), Xbox=Mock(),
                            US_SHA1=hashlib.sha1(rom.read_bytes()).hexdigest(), subprocess=processes):
                self.assertEqual(run(args), 0)
            self.assertEqual(processes.Popen.call_args_list[0].kwargs["env"]["CONKER_FULLSCREEN"], "0")
            self.assertNotIn("CONKER_FULLSCREEN", processes.Popen.call_args_list[1].kwargs["env"])

    def run_protocol(self, args, replay=None, journal=None, crash=False):
        # Model a real peer exit in the middle of the next native state write.
        peer = """
import os, socket, struct, sys
with socket.socket(fileno=int(sys.argv[1])) as sock, sock.makefile("rb") as commands:
    for i in range(4):
        state = struct.pack("<4i3f", 12, 5, 0, 0, i, 0, 0)
        if i == 3 and sys.argv[2] == "True":
            sock.sendall(state[:7])
            os._exit(17)
        sock.sendall(state)
        command = commands.read(1)
        if command == b"\\0":
            sock.sendall(b"f" * 2048)
            break
        assert command == b"\\1" and len(commands.read(16)) == 16  # four words: a version 7 movie
"""
        with self.play["socket_pair"]() as (left, right):
            process = subprocess.Popen([sys.executable, "-c", peer, str(right.fileno()), str(crash)],
                                       pass_fds=(right.fileno(),))
            right.close()
            try:
                return self.play["movie_play"](args, left, Mock(poll=lambda: None),
                                                Mock(sample=lambda: [0x8000, 0, 0]), None,
                                                replay, journal, stop_requested=None)
            finally:
                left.close()
                self.assertEqual(process.wait(timeout=5), 17 if crash else 0)

    def test_crash_leaves_only_confirmed_pads_replayable(self):
        with tempfile.TemporaryDirectory() as work:
            directory = Path(work)
            seed, parent = native_movie.verified_seed(None)
            (directory / "start.eep").write_bytes(seed)
            args = SimpleNamespace(stop_after_pads=None)
            with native_movie.RecordJournal(directory, parent, seed) as journal:
                with self.assertRaisesRegex(ValueError, "exited before the movie boundary"):
                    self.run_protocol(args, journal=journal, crash=True)
                self.assertEqual(journal.pad_count, 2)
            self.assertFalse((directory / "native-movie.json").exists())
            self.assertFalse((directory / "final.eep").exists())
            path = directory / native_movie.JOURNAL_NAME
            with path.open("ab") as file:
                file.write(b'{"pad_count":3')
            prefix = native_movie.load_prefix(directory)
            self.assertEqual(prefix["samples"], [[[0x8000, 0, 0], None, None, None]] * 2)
            self.assertEqual(prefix["endpoint"]["state"]["player"], [2, 0, 0])
            self.assertGreater(prefix["discarded_tail_bytes"], 0)
            raw = path.read_bytes()
            samples, states, endpoint, final = self.run_protocol(args, replay=prefix)
            self.assertEqual((samples, states, endpoint, final),
                             (prefix["samples"], prefix["states"], prefix["endpoint"], b"f" * 2048))
            self.assertEqual(path.read_bytes(), raw)
            path.write_bytes(raw + b"\n")
            with self.assertRaises(ValueError):
                native_movie.load_prefix(directory)
            path.write_bytes(raw)
            (directory / "start.eep").write_bytes(b"x" * 2048)
            with self.assertRaisesRegex(ValueError, "start.eep"):
                native_movie.load_prefix(directory)

    def test_clean_stop_and_legacy_replay(self):
        with tempfile.TemporaryDirectory() as work:
            directory = Path(work)
            seed, parent = native_movie.verified_seed(None)
            (directory / "start.eep").write_bytes(seed)
            args = SimpleNamespace(stop_after_pads=3)
            with native_movie.RecordJournal(directory, parent, seed) as journal:
                result = self.run_protocol(args, journal=journal)
                self.assertEqual(journal.pad_count, 3)
            native_movie.save_session(directory, parent, *result, seed)
            complete = native_movie.load_session(directory)
            self.assertEqual(self.run_protocol(SimpleNamespace(stop_after_pads=None), replay=complete), result)

    def test_seed_descriptor_sealed_and_independent_of_session_file(self):
        seed = bytes(range(256)) * 8
        with self.play["sealed_image"](seed) as fd:
            self.assertEqual(Path(f"/proc/self/fd/{fd}").read_bytes(), seed)
            with self.assertRaises(PermissionError):
                os.pwrite(fd, b"x", 0)

    def test_renderer_exit_and_final_eeprom_timeout(self):
        receive = self.play["receive"]
        for status, finishing, error in [(7, False, "presenter failed"), (0, False, "timed out"),
                                         (None, True, "timed out")]:
            with self.subTest(status=status, finishing=finishing):
                left, right = socket.socketpair()
                with left, right, patch.dict(receive.__globals__, MOVIE_CLOSE_GRACE=.025):
                    left.settimeout(.005)
                    with self.assertRaisesRegex(ValueError, error):
                        receive(left, 2048, Mock(poll=lambda: status), finishing)

    def test_running_renderer_can_wait_past_grace(self):
        receive = self.play["receive"]
        left, right = socket.socketpair()
        with left, right, patch.dict(receive.__globals__, MOVIE_CLOSE_GRACE=.005):
            left.settimeout(.005)
            sender = threading.Timer(.04, right.sendall, args=(b"data",))
            sender.start()
            try:
                self.assertEqual(receive(left, 4, Mock(poll=lambda: None)), b"data")
            finally:
                sender.join()


if __name__ == "__main__":
    unittest.main()
