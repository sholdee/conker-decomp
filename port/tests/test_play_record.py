"""Record, replay and recover a widescreen movie through the launcher's run(), with a stand-in for conker-play.

The stand-in speaks the launcher's protocol and puts its view into each game state, as a wide game changes the real
state. It needs no GPU, SDL or ROM."""
from contextlib import redirect_stderr
import hashlib
from io import StringIO
import json
import os
from pathlib import Path
import runpy
import sys
import tempfile
from types import SimpleNamespace
import time
import unittest
from unittest.mock import Mock, patch

play = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/play"))
native_movie = play["native_movie"]
live_movie = sys.modules["live_movie"]

GAME = """
import json, os, struct, sys
options, mode = sys.argv[2:], os.environ["TEST_GAME_MODE"]
with open(os.environ["TEST_GAME_LOG"], "a") as log:
    log.write(json.dumps(options) + "\\n")
with open(os.environ["TEST_GAME_LOG"] + ".version", "a") as log:
    log.write(os.environ.get("PORT_LIVE_MOVIE_VERSION", "missing") + "\\n")
with open(os.environ["TEST_GAME_LOG"] + ".paks", "a") as log:
    log.write(os.environ.get("PORT_LIVE_PAKS", "none") + "\\n")
if "ignores the stop" in mode:
    import signal
    signal.signal(signal.SIGTERM, signal.SIG_IGN)


def fail(reason):
    print("RT64 preview:", reason, file=sys.stderr, flush=True)
    if "CONKER_READY_FD" in os.environ:
        text = b"E" + reason.encode()
        middle = text.index(b"Q") if "in parts" in mode else len(text)
        os.write(int(os.environ["CONKER_READY_FD"]), text[:middle])
        if text[middle:]:
            __import__("time").sleep(.5)  # the launcher asks every 0.25 s
            os.write(int(os.environ["CONKER_READY_FD"]), text[middle:])
    if "then goes on" in mode:
        return
    if "then hangs" in mode:
        __import__("time").sleep(60)
    os._exit(2)


if mode == "no Vulkan":
    sys.exit(2)
if mode.startswith("no device") and "PORT_LIVE_PAD_FD" in os.environ and "CONKER_READY_FD" in os.environ:
    fail("no device (vkQueueSubmit)")
view = None
for option in options:
    if option.startswith("--widescreen"):
        view = [int(n) for n in (option.partition("=")[2] or os.environ["TEST_GAME_WINDOW"]).split(":")]
if "CONKER_READY_FD" in os.environ:
    os.write(int(os.environ["CONKER_READY_FD"]), b"1" + (struct.pack("<ii", *view) if view else b""))
if "PORT_LIVE_PAD_FD" not in os.environ:  # the separate presenter of --pipe
    sys.stdin.buffer.read()
    if mode == "presenter hangs":
        __import__("time").sleep(60)
    sys.exit()
if mode == "closed at once":
    if "CONKER_READY_FD" in os.environ:
        os.write(int(os.environ["CONKER_READY_FD"]), b"Q")
    else:
        __import__("time").sleep(1)  # the separate presenter ends first
pads = int(os.environ["PORT_LIVE_PAD_FD"])
if mode == "stall" and "PORT_STALL_FD" in os.environ:  # a long wait of the game, in its format
    os.write(int(os.environ["PORT_STALL_FD"]), b"stall t=1.000 ms=60.0 thread=game call=test faults=0\\n")
if mode == "stall":
    __import__("time").sleep(.15)  # the boot: the launcher logs no wait for the first state
# Version 6 (port/src/platform/cont.c): each state is followed by the device changes since the last read. In live play with the
# audio path this stand-in's device changes at every third read; a replay gives it the recorded changes, which it
# reports back.
device = "PORT_LIVE_MOVIE" in os.environ and int(os.environ.get("PORT_LIVE_MOVIE_VERSION", "0")) >= 6
if mode == "old program":  # a game program from before version 6
    device = False
with open(os.environ["TEST_GAME_LOG"] + ".audio", "a") as log:
    log.write(json.dumps([os.environ.get("PORT_AUDIO_MIXER"), "PORT_LIVE_AUDIO_FD" in os.environ]) + "\\n")
changes = []
mixer = os.environ.get("PORT_AUDIO_MIXER") == "1" or mode == "changes without audio"
with os.fdopen(pads, "rb") as commands:
    read = 0
    while True:
        if mode == "stall" and read == 3:
            __import__("time").sleep(.15)  # a slow picture
        if mode == "stall" and read == 5:
            __import__("time").sleep(.065)  # a picture of three fields, under the state threshold
        if "PORT_LIVE_PAKS" in os.environ:  # the motor byte of the Rumble Paks (port/src/platform/cont.c)
            os.write(pads, bytes([read % 2]))
        state = struct.pack("<4i3f", 12, 5, 0, 0, (view or [292])[0], read, 0)
        if device:
            state += struct.pack(f"<H{len(changes)}I", len(changes), *changes)
        os.write(pads, state)
        command = commands.read(1)
        if command == bytes(1):
            os.write(pads, bytes(100 if mode.startswith("error before save") else 2048))
            if mode.startswith("error"):
                fail("broken")
            if mode.startswith("hang after save"):
                __import__("time").sleep(60)
            break
        if command == b"\\x03":
            assert device
            count, = struct.unpack("<H", commands.read(2))
            changes = list(struct.unpack(f"<{count}I", commands.read(4 * count)))
            if mode == "device drifts":  # a replay whose audio runs another way
                changes = [ordinal + 1 for ordinal in changes]
        else:
            assert command == b"\\x01"
            changes = [7 * read + 1] if device and mixer and read % 3 == 1 else []
        words = 16 if os.environ.get("PORT_LIVE_PADS") else 4  # four words with a boot mask (port/src/platform/cont.c)
        assert len(commands.read(words)) == words
        read += 1
        if read == 11 and "PORT_LIVE_SAVE_FD" in os.environ:
            os.write(int(os.environ["PORT_LIVE_SAVE_FD"]), bytes([9]) + b"progress")
        if read == 12 and (mode == "crash" or mode.startswith("no device")):
            os._exit(9)
        if read == 12 and mode.startswith("lost device"):
            fail("the graphics device was lost (vkQueueSubmit) in " + sys.argv[1])
        if read == 12 and mode.endswith("closed"):
            os.write(int(os.environ["CONKER_READY_FD"]), b"Q")
"""


class RecordedPlay(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.work = Path(work.name)
        self.log = self.work / "started"
        self.rom = self.work / "rom"
        self.rom.write_bytes(b"test ROM")
        game = self.work / "game"
        game.write_text(f"#!{sys.executable}\n{GAME}")
        game.chmod(0o700)
        self.saved = ["interpolation", "widescreen"]
        # Each program exists, so only the stored view can refuse one.
        stubs = dict(PLAY=game, GPU=game, NATIVE=game, NATIVE_RT64=game, PRESENTER=self.work / "missing",
                     US_SHA1=hashlib.sha1(b"test ROM").hexdigest(), Xbox=self.controller,
                     controller_removed=lambda sdl: False, play_graphics=lambda presenter, args: self.saved,
                     # A slow test machine, or one that is short of memory, writes no stalls.log.
                     STALL_SECONDS=10, STATE_STALL_SECONDS=10, major_faults=lambda: 0)
        patcher = patch.dict(play["run"].__globals__, stubs)
        patcher.start()
        self.addCleanup(patcher.stop)

    def controller(self):
        xbox = Mock(handle=True)
        xbox.controllers.return_value = {0: "pad"}
        xbox.sample.side_effect = ([0x8000 * (n % 5 == 0), n % 100 - 50, 3] for n in range(1000))
        return xbox

    def run_play(self, mode="", window="16:9", status=0, **options):
        """Return the options of each game that this run started. Errors of run() pass through."""
        args = dict(controllers=False, controller=None, rom=self.rom, renderer="rt64", pipe=False, rdp_words=False,
                    presenter="auto", window=True, frames=None, trace=False, audio=False, fast=True, virtual=None,
                    record=None, no_record=False, replay=None, recover=None, out=None, from_session=None,
                    stop_after_pads=None)
        self.log.write_text("")
        Path(f"{self.log}.version").write_text("")
        env = dict(TEST_GAME_MODE=mode, TEST_GAME_LOG=str(self.log), TEST_GAME_WINDOW=window)
        with patch.dict(os.environ, env), redirect_stderr(StringIO()) as self.report:
            self.assertEqual(play["run"](SimpleNamespace(**args | options)), status, self.report.getvalue())
        return self.started()

    def started(self):
        return [json.loads(line) for line in self.log.read_text().splitlines()]

    def versions(self):
        """PORT_LIVE_MOVIE_VERSION of each game that the last run started."""
        return Path(f"{self.log}.version").read_text().split()

    def assert_view(self, movie, view, pads):
        self.assertEqual((movie["version"], movie.get("view_aspect")), (native_movie.CURRENT_VERSION, view))
        self.assertEqual(len(movie["samples"]), pads)
        self.assertEqual({state["player"][0] for state in movie["states"]}, {(view or [292])[0]})

    def record_crash(self, view):
        partial = self.work / "partial"
        # The launcher can see the closed channel or the exit status first.
        with self.assertRaisesRegex(ValueError, "game exited before the movie boundary|presenter failed with status 9"):
            self.run_play("crash", window="%d:%d" % tuple(view), record=partial)
        self.assertFalse((partial / "native-movie.json").exists())
        self.assert_view(native_movie.load_prefix(partial), view, 11)
        return partial

    def test_recording_stores_its_view_and_replays_in_it(self):
        for window, view in (("146:81", [146, 81]), ("16:9", [16, 9]), ("1280:800", [1280, 800]), ("292:216", None)):
            with self.subTest(window=window):
                self.saved = ["interpolation", "widescreen"]
                session = self.work / window.replace(":", "x")
                self.assertEqual(self.run_play(window=window, record=session, stop_after_pads=30),
                                 [["--interpolation", "--frame-rate=60", "--widescreen"]])
                self.assert_view(native_movie.load_session(session), view, 30)
                self.assert_view(native_movie.load_prefix(session), view, 30)
                stored = ["--widescreen=%d:%d" % tuple(view)] if view else []
                # Neither the window nor the saved setting changes the view of a replay.
                for self.saved in ([], ["widescreen"]):
                    self.assertEqual(self.run_play(window="1152:700", replay=session), [stored])
                    self.assertIn("Replay matched all 30 samples", self.report.getvalue())

    def test_long_waits_go_to_the_recorded_session(self):
        def samples():
            for n in range(1000):
                if n == 5:
                    __import__("time").sleep(.06)
                yield [0, 0, 0]
        xbox = Mock(handle=True, **{"controllers.return_value": {0: "pad"}, "sample.side_effect": samples()})
        slow = patch.dict(play["run"].__globals__, Xbox=lambda: xbox, STALL_SECONDS=.05, STATE_STALL_SECONDS=.1)
        slow.start()
        self.addCleanup(slow.stop)
        session = self.work / "session"
        self.run_play("stall", record=session, stop_after_pads=10)
        lines = (session / "stalls.log").read_text().splitlines()
        self.assertIn("stall t=1.000 ms=60.0 thread=game call=test faults=0", lines)
        launcher = [line for line in lines if "thread=launcher call=controller-sample " in line]
        self.assertEqual(len(launcher), 1, lines)
        self.assertRegex(launcher[0], r"^stall t=\d+\.\d{3} ms=\d+\.\d thread=launcher call=controller-sample faults=\d+$")
        # The slow picture gives one line, the picture under the threshold and the boot none.
        self.assertEqual(len([line for line in lines if " call=game-state-wait " in line]), 1, lines)
        self.assertIsNone(play["run"].__globals__["stall_fd"])
        # A replay gets no stall file: the recorded session stays as it was.
        before = (session / "stalls.log").read_bytes()
        self.run_play("stall", replay=session)
        self.assertEqual((session / "stalls.log").read_bytes(), before)

    def test_the_shipped_stall_thresholds(self):
        # setUp and the other tests patch these values in the module, so this one reads the copy that runpy took
        # at load, and the values of the game and the renderer, which write to the same file.
        self.assertEqual((play["STALL_SECONDS"], play["STATE_STALL_SECONDS"], play["STALL_MAX"]), (.05, .1, 1_000_000))
        port = Path(__file__).resolve().parents[1]
        host = (port / "include/port/host.h").read_text()
        self.assertIn("#define PORT_STALL_NS 50000000ull\n", host)
        self.assertIn("#define PORT_STALL_MAX 1000000\n", host)
        renderer = (port / "rt64/conker/rt64_conker_stall.h").read_text()
        self.assertIn("file.st_size >= 1000000", renderer)
        self.assertEqual(renderer.count("double limit = 50"), 2)
        inproc = (port / "rt64/inproc.cpp").read_text()
        self.assertIn('Conker::stall(now, "video", "latch", 150);', inproc)

    def test_one_write_for_each_launcher_line(self):
        import socket
        reader, writer = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.addCleanup(reader.close)
        self.addCleanup(writer.close)
        g = play["run"].__globals__
        with patch.dict(g, stall_fd=writer.fileno(), stall_faults=0, STALL_SECONDS=.05):
            play["run"].__globals__["stall"](__import__("time").monotonic() - .06, "test")
            self.assertEqual(g["stall_fd"], writer.fileno())
        reader.setblocking(False)
        line = reader.recv(256).decode()  # one datagram is one write
        self.assertRegex(line, r"^stall t=\d+\.\d{3} ms=\d+\.\d thread=launcher call=test faults=\d+\n$")
        with self.assertRaises(BlockingIOError):
            reader.recv(256)

    def test_a_full_or_failed_stall_log_never_stops_play(self):
        def samples():
            for n in range(1000):
                if n in (5, 7):
                    __import__("time").sleep(.06)
                yield [0, 0, 0]
        for name, limit in (("/dev/full", 1_000_000), ("stalls.log", 0)):
            with self.subTest(log=name):
                xbox = Mock(handle=True, **{"controllers.return_value": {0: "pad"}, "sample.side_effect": samples()})
                with patch.dict(play["run"].__globals__, Xbox=lambda: xbox, STALL_SECONDS=.05, STALL_NAME=name,
                                STALL_MAX=limit):
                    session = self.work / f"session-{limit}"
                    self.run_play("", record=session, stop_after_pads=10)
                self.assertTrue((session / "native-movie.json").exists())
                self.assertIsNone(play["run"].__globals__["stall_fd"])
                if not limit:  # two slow samples: one last line, and nothing after it
                    self.assertEqual((session / name).read_bytes(), b"stall log full thread=launcher\n")

    def test_option_decides_the_view_of_a_recording(self):
        for self.saved, wide, view in (([], True, [16, 9]), (["widescreen"], False, None)):
            with self.subTest(saved=self.saved):
                session = self.work / str(wide)
                self.run_play(record=session, stop_after_pads=5, widescreen=wide)
                self.assert_view(native_movie.load_session(session), view, 5)
                # The opposite option does not change the replay.
                self.run_play(replay=session, widescreen=not wide)
                self.assertIn("Replay matched all 5 samples", self.report.getvalue())

    def test_recovery_keeps_the_view_of_a_crashed_recording(self):
        partial = self.record_crash([1280, 800])
        self.saved = []
        recovered = self.work / "recovered"
        self.assertEqual(self.run_play(recover=partial, out=recovered), [["--widescreen=1280:800"]])
        self.assert_view(native_movie.load_session(recovered), [1280, 800], 11)
        self.assertEqual(self.run_play(replay=recovered), [["--widescreen=1280:800"]])

    def test_old_movies_keep_their_behavior(self):
        # The game has the free-play music repair only with PORT_LIVE_MOVIE_VERSION 3 or more
        # (port/src/replay/oracleseq.c). The launcher gives a new recording the current version, and a replay or a recovery
        # the movie's own version.
        session = self.work / "new"
        self.run_play(record=session, stop_after_pads=5)
        self.assertEqual(self.versions(), [str(native_movie.CURRENT_VERSION)])
        self.run_play(replay=session)
        self.assertEqual(self.versions(), [str(native_movie.CURRENT_VERSION)])
        # Movies and journals of versions 1 to 3, as the launcher wrote them before version 6, and of version 6 (one
        # controller, one pad word, no pak), as it wrote them before version 7.
        for version, view in ((1, None), (2, [16, 9]), (3, None), (3, [16, 9]), (6, None), (6, [16, 9])):
            with self.subTest(version=version):
                old = self.work / f"old{version}-{bool(view)}"
                old.mkdir()
                seed = b"\xff" * 2048
                (old / "start.eep").write_bytes(seed)
                pads = [[0, 0, 0]] * 4
                x = (view or [292])[0]
                states = [dict(level=12, checkpoint_spawn=5, frontend=0, cutscene=0, player=[x, n, 0]) for n in range(5)]
                with native_movie.RecordJournal(old, None, seed) as journal:
                    journal.view, journal.version = view, version
                    journal.boundary(states[0], None)
                    for n, pad in enumerate(pads):
                        journal.boundary(states[n + 1], pad)
                native_movie.save_session(old, None, pads, states[:4], dict(pad_count=4, state=states[4]),
                                          bytes(2048), seed, view, version)
                self.assertEqual(native_movie.load_session(old)["version"], version)
                self.run_play(replay=old)
                self.assertIn("Replay matched all 4 samples", self.report.getvalue())
                self.assertEqual(self.versions(), [str(version)])
                recovered = self.work / f"recovered{version}-{bool(view)}"
                self.run_play(recover=old, out=recovered)
                self.assertEqual(self.versions(), [str(version)])
                self.assertEqual((native_movie.load_session(recovered)["version"],
                                  native_movie.load_session(recovered).get("view_aspect")), (version, view))
                # A version 6 movie keeps one pad word for each read: the game gets no PORT_LIVE_PADS.
                for movie in (old, recovered):
                    loaded = native_movie.load_session(movie)
                    self.assertNotIn("boot_ports", loaded)
                    self.assertNotIn("paks", loaded)

    def audio(self):
        """[PORT_AUDIO_MIXER, whether PORT_LIVE_AUDIO_FD was set] of each game that the last run started."""
        return [json.loads(line) for line in Path(f"{self.log}.audio").read_text().splitlines()]

    def record_audio(self, session):
        """Record with the game's audio path. The sound helper starts muted, so it opens no device and needs no SDL."""
        with patch.dict(play["run"].__globals__, sound_muted=lambda *_: True):
            self.run_play(record=session, stop_after_pads=12, audio=True)

    def test_a_recording_keeps_the_device_changes_and_its_replay_gives_them_back(self):
        # Version 6: the stand-in's device changes at reads 1, 4, 7 ... (ordinals 8, 29, 50 ...), reported with the
        # state of the next read. The journal, the movie and a recovery keep them, and a replay gives them back.
        Path(f"{self.log}.audio").write_text("")
        session = self.work / "session"
        self.record_audio(session)
        self.assertEqual(self.audio(), [["1", True]])
        expected = [[n + 1, 7 * n + 1] for n in range(1, 12, 3)]
        movie = native_movie.load_session(session)
        self.assertEqual((movie["audio"], movie["device"]), (True, expected))
        self.assertEqual(native_movie.load_prefix(session)["device"], expected)
        rows = [json.loads(line) for line in (session / native_movie.JOURNAL_NAME).read_text().splitlines()[1:]]
        self.assertEqual([[row["pad_count"], row["device"]] for row in rows if "device" in row],
                         [[n, [k]] for n, k in expected])
        self.run_play(replay=session)
        self.assertIn("Replay matched all 12 samples", self.report.getvalue())
        recovered = self.work / "recovered"
        self.run_play(recover=session, out=recovered)
        self.assertEqual(native_movie.load_session(recovered)["device"], expected)
        # A recording without sound has no audio path and no device changes, and its replay has none either.
        silent = self.work / "silent"
        self.run_play(record=silent, stop_after_pads=12)
        movie = native_movie.load_session(silent)
        self.assertEqual((movie["audio"], movie["device"]), (False, []))
        Path(f"{self.log}.audio").write_text("")
        self.run_play(replay=silent, fast=False)
        self.assertEqual(self.audio(), [[None, False]])

    def test_device_changes_without_the_audio_path_stop_the_recording(self):
        # The game reports a change only on its audio path (port/src/platform/sp.c). A program that does so without it is wrong.
        with self.assertRaisesRegex(ValueError, "invalid native device changes"):
            self.run_play("changes without audio", record=self.work / "session", stop_after_pads=12)

    def test_a_version_6_movie_replays_its_device_changes_with_one_pad_word(self):
        # Command 3 carries the pad words of the read: one for version 6, which has no PORT_LIVE_PADS. The movie of a
        # recording, as version 6 (one pad, no boot_ports, no paks), replays its device changes. A replay that sent
        # four words would put three of them in the place of the next command.
        session = self.work / "session"
        self.record_audio(session)
        path = session / "native-movie.json"
        movie = json.loads(path.read_text())
        expected = [[n + 1, 7 * n + 1] for n in range(1, 12, 3)]
        self.assertEqual(movie["device"], expected)
        del movie["movie_sha256"], movie["paks"], movie["boot_ports"]
        movie["version"] = native_movie.AUDIO_VERSION
        movie["samples"] = [sample[0] for sample in movie["samples"]]
        movie["movie_sha256"] = live_movie.sha256(live_movie.canonical_json(movie))
        path.write_bytes(live_movie.canonical_json(movie))
        self.assertEqual(native_movie.load_session(session)["version"], 6)
        self.run_play(replay=session)
        self.assertIn("Replay matched all 12 samples", self.report.getvalue())
        self.assertEqual(self.versions(), ["6"])

    def test_a_replay_whose_device_changes_differ_stops(self):
        session = self.work / "session"
        self.record_audio(session)
        with self.assertRaisesRegex(ValueError, r"native device changes differ before pad 3: \[9\]"):
            self.run_play("device drifts", replay=session)

    def test_a_game_program_from_before_version_6_stops_the_recording(self):
        # The old program sends only the state and waits for a command. The launcher must not wait for ever.
        start = time.monotonic()
        with patch.dict(play, MOVIE_CLOSE_GRACE=1.0):
            with self.assertRaisesRegex(ValueError, "does not send the device changes of movie version 6. "
                                                    "Rebuild conker-play"):
                self.run_play("old program", record=self.work / "session", stop_after_pads=12)
        self.assertLess(time.monotonic() - start, 30)

    def test_a_replay_has_the_recorded_audio_path(self):
        # A movie recorded with sound replays with the mixer, also with --fast, but without the sound channel.
        session = self.work / "session"
        self.run_play(record=session, stop_after_pads=5)
        movie = json.loads((session / "native-movie.json").read_text())
        del movie["movie_sha256"]
        movie["audio"] = True
        movie["movie_sha256"] = native_movie.sha256(native_movie.canonical_json(movie))
        (session / "native-movie.json").write_bytes(native_movie.canonical_json(movie))
        Path(f"{self.log}.audio").write_text("")
        self.run_play(replay=session)
        self.assertIn("Replay matched all 5 samples", self.report.getvalue())
        self.assertEqual(self.audio(), [["1", False]])
    def test_movie_with_paks(self):
        """Python play records no pak (version 7, paks 0), and replays and recovers a movie with paks as recorded:
        the game gets PORT_LIVE_PAKS and sends its motor byte before each state, which Python play reads and leaves."""
        session = self.work / "new"
        Path(f"{self.log}.paks").write_text("")
        self.run_play(record=session, stop_after_pads=5)
        movie = native_movie.load_session(session)
        self.assertEqual((movie["version"], movie["boot_ports"], movie["paks"]), (7, 1, 0))
        self.assertEqual(Path(f"{self.log}.paks").read_text().split(), ["none"])
        paks = self.work / "paks"
        paks.mkdir()
        seed = b"\xff" * 2048
        (paks / "start.eep").write_bytes(seed)
        pads = [[[0, 0, 0], None, None, None]] * 4
        states = [dict(level=12, checkpoint_spawn=5, frontend=0, cutscene=0, player=[16.0, n, 0]) for n in range(5)]
        with native_movie.RecordJournal(paks, None, seed) as journal:
            journal.view, journal.boot_ports, journal.paks = [16, 9], 1, 1
            journal.boundary(states[0], None)
            for n, pad in enumerate(pads):
                journal.boundary(states[n + 1], pad)
        native_movie.save_session(paks, None, pads, states[:4], dict(pad_count=4, state=states[4]), bytes(2048), seed,
                                  [16, 9], 7, boot_ports=1, paks=1)
        for source in (dict(replay=paks), dict(recover=paks, out=self.work / "recovered")):
            with self.subTest(**source):
                Path(f"{self.log}.paks").write_text("")
                self.run_play(**source)
                self.assertRegex(self.report.getvalue(), "Replay matched all 4 samples|Recovered 4 pads")
                self.assertEqual(Path(f"{self.log}.paks").read_text().split(), ["1"])
        self.assertEqual(native_movie.load_session(self.work / "recovered")["paks"], 1)

    def test_only_rt64_in_the_game_window_accepts_a_wide_movie(self):
        partial = self.record_crash([16, 9])
        session = self.work / "session"
        self.run_play(record=session, stop_after_pads=5)
        out = self.work / "out"
        for source in (dict(replay=session), dict(recover=partial, out=out)):
            for mode in (dict(renderer="software", presenter="python"), dict(pipe=True), dict(rdp_words=True)):
                with self.subTest(**source, **mode):
                    with self.assertRaisesRegex(ValueError, "uses widescreen, which needs RT64"):
                        self.run_play(**source, **mode)
                    self.assertEqual(self.started(), [])
                    self.assertFalse(out.exists())

    def test_error_after_the_final_save_keeps_the_session(self):
        session = self.work / "session"
        self.run_play("error after save", status=1, record=session, stop_after_pads=30)
        self.assertIn("exited with status 2", self.report.getvalue())
        self.assertNotIn("Vulkan", self.report.getvalue())
        self.assertEqual((session / "final.eep").read_bytes(), bytes(2048))
        self.assert_view(native_movie.load_session(session), [16, 9], 30)
        self.run_play(replay=session)
        # A replay with the same error fails.
        self.run_play("error after save", status=1, replay=session)
        self.assertNotIn("Replay matched", self.report.getvalue())
        self.assertIn("exited with status 2", self.report.getvalue())
        # A recovery saves the session and then reports the error.
        recovered = self.work / "recovered"
        self.run_play("error after save", status=1, recover=session, out=recovered)
        self.assert_view(native_movie.load_session(recovered), [16, 9], 30)
        self.assertTrue((recovered / "recovery.json").is_file())

    def test_hang_after_the_final_save_keeps_the_session(self):
        session = self.work / "session"
        with patch.dict(play["run"].__globals__, GAME_END_GRACE=.2), \
                self.assertRaisesRegex(ValueError, "The game did not end after its final save"):
            self.run_play("hang after save", record=session, stop_after_pads=5)
        self.assert_view(native_movie.load_session(session), [16, 9], 5)

    def test_hang_of_a_separate_presenter_keeps_the_session(self):
        for mode, grace in (("", 30), ("presenter hangs", .2)):
            session = self.work / f"session{grace}"
            with patch.dict(play["run"].__globals__, PRESENTER_END_GRACE=grace):
                if mode:
                    with self.assertRaisesRegex(ValueError, "The presenter did not end after the game"):
                        self.run_play(mode, record=session, stop_after_pads=5, pipe=True)
                else:
                    self.run_play(mode, record=session, stop_after_pads=5, pipe=True)
            self.assert_view(native_movie.load_session(session), None, 5)

    def test_reset_connection_is_the_end_of_the_game(self):
        with play["socket_pair"]() as (launcher, game):
            launcher.settimeout(.25)
            # The game ends with data that it did not read, so the launcher gets a reset and not an end of file.
            launcher.sendall(b"\0")
            game.sendall(b"last")
            game.close()
            with self.assertRaisesRegex(ValueError, "game exited before the movie boundary"):
                play["receive"](launcher, 5, Mock(poll=lambda: None), finishing=True)

    def test_failed_start_names_the_driver(self):
        for reason, named in ((OSError("no window"), True), (ValueError("RT64 game missing"), False)):
            with redirect_stderr(StringIO()) as report, \
                    patch.dict(play["run"].__globals__, require_game=Mock(), presenter_command=Mock()):
                play["fallback"](SimpleNamespace(renderer="rt64"), reason)
            self.assertEqual("RT64 needs a graphics card" in report.getvalue(), named)
            self.assertIn("Starting in N64 mode", report.getvalue())

    def test_disk_error_in_a_recovery_frees_the_directory(self):
        partial = self.record_crash([16, 9])
        out = self.work / "out"
        write = Path.write_bytes

        def full(name, other=None):
            def write_bytes(path, data):
                if path != out / name:
                    return write(path, data)
                write(path, data[:10])
                if other:
                    write(out / other, b"mine")
                raise OSError(28, "No space left on device")
            return patch.object(Path, "write_bytes", write_bytes)

        for name in ("start.eep", "recovery.json", "final.eep", ".native-movie.tmp"):
            with self.subTest(name=name), full(name), self.assertRaisesRegex(OSError, "No space left"):
                self.run_play(recover=partial, out=out)
            self.assertFalse(out.exists())
        # One file of another program keeps the whole directory.
        with full("final.eep", "notes.txt"), self.assertRaisesRegex(OSError, "No space left"):
            self.run_play(recover=partial, out=out)
        self.assertEqual({path.name for path in out.iterdir()}, {"start.eep", "recovery.json", "final.eep", "notes.txt"})
        self.assertEqual((out / "notes.txt").read_bytes(), b"mine")
        self.assert_view(native_movie.load_prefix(partial), [16, 9], 11)
        self.run_play(recover=partial, out=self.work / "other")

    def test_failed_recovery_keeps_a_directory_that_replaced_its_own(self):
        partial = self.record_crash([16, 9])
        out, older = self.work / "out", self.work / "older"
        older.mkdir()
        for name in ("start.eep", "final.eep"):
            (older / name).write_bytes(b"mine")
        write = Path.write_bytes

        def swap(path, data):
            if path != out / "final.eep":
                return write(path, data)
            out.rename(self.work / "moved")
            older.rename(out)
            raise OSError(5, "Input/output error")

        with patch.object(Path, "write_bytes", swap), self.assertRaisesRegex(OSError, "Input/output error"):
            self.run_play(recover=partial, out=out)
        self.assertEqual({path.name: path.read_bytes() for path in out.iterdir()},
                         {"start.eep": b"mine", "final.eep": b"mine"})

    def test_failed_recovery_keeps_a_directory_without_a_file_number(self):
        out = self.work / "out"
        out.mkdir()
        (out / "start.eep").write_bytes(b"mine")
        with patch.object(Path, "lstat", return_value=SimpleNamespace(st_dev=1, st_ino=0)):
            play["discard_failed_recovery"](out, play["folder_identity"](out))
        self.assertEqual((out / "start.eep").read_bytes(), b"mine")

    def test_error_before_the_final_save_leaves_the_journal(self):
        session = self.work / "session"
        with self.assertRaisesRegex(ValueError, "game exited before the movie boundary"):
            self.run_play("error before save", record=session, stop_after_pads=30)
        self.assertEqual({path.name for path in session.iterdir()}, {"start.eep", "native-partial.jsonl"})
        self.assert_view(native_movie.load_prefix(session), [16, 9], 30)

    def test_final_save_of_a_failed_game_is_read(self):
        with play["socket_pair"]() as (launcher, game):
            launcher.settimeout(.25)
            game.sendall(bytes(2048))
            game.close()
            # The status is already known when the launcher starts to read.
            self.assertEqual(len(play["receive"](launcher, 2048, Mock(poll=lambda: 2), finishing=True)), 2048)
            with self.assertRaisesRegex(ValueError, "game exited before the movie boundary"):
                play["receive"](launcher, 1, Mock(poll=lambda: 2), finishing=True)

    def test_failed_recovery_can_use_the_same_directory_again(self):
        partial = self.record_crash([16, 9])
        out = self.work / "out"
        with self.assertRaisesRegex(ValueError, "RT64 cannot start.*RT64 needs a graphics card"):
            self.run_play("no Vulkan", recover=partial, out=out)
        self.assertFalse(out.exists())
        self.run_play(recover=partial, out=out)
        files = {path.name: path.read_bytes() for path in out.iterdir()}
        self.assertEqual(set(files), {"start.eep", "final.eep", "native-movie.json", "recovery.json"})
        # A directory from an earlier call stays as it is, even with only the starting save in it.
        other = self.work / "other"
        other.mkdir()
        (other / "start.eep").write_bytes(b"mine")
        for directory in (out, other):
            with self.assertRaises(FileExistsError):
                self.run_play("no Vulkan", recover=partial, out=directory)
        self.assertEqual({path.name: path.read_bytes() for path in out.iterdir()}, files)
        self.assertEqual([path.read_bytes() for path in other.iterdir()], [b"mine"])

    def test_failed_recovery_keeps_other_files(self):
        partial = self.record_crash([16, 9])
        out = self.work / "out"

        def launch(args, directory, *unused, **options):
            (directory / "notes.txt").write_text("mine")
            raise ValueError("stopped")

        with patch.dict(play["run"].__globals__, launch=launch), self.assertRaisesRegex(ValueError, "stopped"):
            self.run_play(recover=partial, out=out)
        self.assertEqual({path.name for path in out.iterdir()}, {"start.eep", "notes.txt"})


if __name__ == "__main__":
    unittest.main()
