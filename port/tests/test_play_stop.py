import ctypes
from datetime import datetime
from contextlib import ExitStack, redirect_stderr
from io import StringIO
import os
from pathlib import Path
import runpy
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

play = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/play"))


class PresenterTests(unittest.TestCase):
    def virtual_pad(self):
        try:
            xbox = play["Xbox"]()
        except OSError as exc:
            self.skipTest(f"virtual controller test requires host SDL2 ({exc})")
        if not hasattr(xbox.sdl, "SDL_JoystickAttachVirtual"):
            self.skipTest("SDL virtual controllers unavailable")
        pad = play["VirtualPad"](xbox)
        self.addCleanup(xbox.sdl.SDL_FlushEvents, 0x600, 0x659)  # Include the virtual pad's removal.
        self.addCleanup(pad.close)
        xbox.open(pad.index)
        self.addCleanup(xbox.close)
        return xbox, pad

    def test_release_and_repress_between_game_reads(self):
        xbox, pad = self.virtual_pad()

        def press(down):
            self.assertEqual(pad.sdl.SDL_JoystickSetVirtualButton(pad.handle, 0, down), 0)
            for axis in (2, 3, 4):  # C right, C down, Z
                self.assertEqual(pad.sdl.SDL_JoystickSetVirtualAxis(pad.handle, axis, 32767 if down else 0), 0)
            pad.sdl.SDL_JoystickUpdate()

        with play["socket_pair"](socket.SOCK_SEQPACKET) as (launcher, view):
            menu = play["MenuControl"](launcher)
            self.addCleanup(menu.free_word, xbox, 0)
            press(True)
            view.sendall(b"open")
            view.sendall(b"close")
            self.assertTrue(menu.wait(xbox))
            self.assertEqual(menu.free_word(xbox, xbox.sample()[0] << 16), 0)
            press(False)
            press(True)
            self.assertTrue(menu.wait(xbox))
            self.assertEqual(menu.free_word(xbox, xbox.sample()[0] << 16), 0xa0050000)

    def test_release_with_saturated_joystick_queue(self):
        xbox, pad = self.virtual_pad()
        sdl = xbox.sdl
        # Add raw joystick motion in batches. SDL2 holds at most 65,535 events.
        motion = ((ctypes.c_uint64 * 7) * 4096)()
        for event in motion:
            event[0] = 0x600  # SDL_JOYAXISMOTION

        def button(down):
            self.assertEqual(sdl.SDL_JoystickSetVirtualButton(pad.handle, 0, down), 0)
            sdl.SDL_JoystickUpdate()

        def read():
            self.assertTrue(menu.wait(xbox))
            return menu.free_word(xbox, xbox.sample()[0] << 16)

        with play["socket_pair"](socket.SOCK_SEQPACKET) as (launcher, view):
            menu = play["MenuControl"](launcher)
            self.addCleanup(menu.free_word, xbox, 0)
            for between_reads in (False, True):
                button(True)
                view.sendall(b"open")
                view.sendall(b"close")
                self.assertEqual(read(), 0)
                for _ in range(16):
                    added = sdl.SDL_PeepEvents(motion, len(motion), 0, 0, 0xffff)  # SDL_ADDEVENT
                    self.assertGreater(added, 0)
                    if not between_reads:
                        self.assertEqual(read(), 0)
                if between_reads:
                    # Even one more motion cannot fit.
                    self.assertEqual(sdl.SDL_PeepEvents(motion, 1, 0, 0, 0xffff), 0)
                button(False)
                button(True)
                self.assertEqual(read(), 0x80000000)
                self.assertEqual(read(), 0x80000000)
                self.assertEqual(sdl.SDL_PeepEvents(None, 0, 1, 0x600, 0x652), 0)

    def test_menu_socket_close_requires_a_normal_window_exit(self):
        launch = play["launch"]
        presenter = [str(play["PRESENTER"])]
        xbox = Mock(handle=None)
        xbox.controllers.return_value = {}
        xbox.reopen.return_value = None
        args = SimpleNamespace(renderer="software", record=None, frames=None, fast=True, trace=False,
                               audio=False, rom=None)
        popen = subprocess.Popen

        def start(command, **kwargs):
            if command == presenter:
                code = 'os.close(int(os.environ["CONKER_FRONT_FD"]))'
                if broken:
                    code += '\nos.read(0, 1)'  # Keep reading video until the game exits.
            else:
                code = """
pad = int(os.environ["PORT_LIVE_PAD_FD"])
while True:
    os.write(pad, bytes([1]))
    os.read(pad, 4)
"""
            return popen([sys.executable, "-c", "import os, signal\nsignal.alarm(5)\n" + code], **kwargs)

        def run():
            return launch(args, None, None, None, None, xbox, None, None, None,
                          render=presenter, recovering=False, stop_requested=None)

        with patch.object(subprocess, "Popen", start), redirect_stderr(StringIO()):
            broken = False
            self.assertEqual(run(), 0)
            broken = True
            with self.assertRaisesRegex(ValueError, "menu"):
                run()

    def test_rt64_and_controllers_skip_software_preferences(self):
        # With no ROM, reaching the ROM check means RT64 passed argument and binary selection.
        home = tempfile.TemporaryDirectory()
        self.addCleanup(home.cleanup)
        folders = {name: home.name for name in ("HOME", "XDG_DATA_HOME", "XDG_CONFIG_HOME", "APPDATA", "LOCALAPPDATA")}
        for flags in (["--no-record", "--pipe"], ["--no-record", "--rdp-words"],
                      ["--renderer", "rt64"], ["--controllers"], []):
            with self.subTest(flags=flags), patch.object(sys, "argv", [play["__file__"], *flags]), \
                    patch.dict(os.environ, folders, clear=True), patch.object(Path, "is_file", return_value=True), \
                    patch("live_movie.Xbox") as xbox, patch("os.access", return_value=True), \
                    patch.object(subprocess, "check_output") as query, redirect_stderr(StringIO()) as terminal:
                xbox.return_value.controllers.return_value = {}
                if "--no-record" in flags:
                    query.return_value = "[video]\nrenderer = software\n[audio]\nenabled = false\nvolume = 20\n"
                else:
                    query.side_effect = PermissionError("presenter cannot execute")
                with self.assertRaises(SystemExit) as exit_status:
                    runpy.run_path(play["__file__"], run_name="__main__")
                expected = (0, "") if "--controllers" in flags else (
                    1, "Supply your retail US ROM with --rom FILE or CONKER_ROM\n")
                self.assertEqual((exit_status.exception.code, terminal.getvalue()), expected)
                # Ordinary play asks only if Record sessions is on, and it records if nothing answers.
                self.assertEqual(query.call_count, int(flags in (["--renderer", "rt64"], [])))

    def test_software_menu_owns_input_and_audio_after_vulkan_fallback(self):
        # The game asks for one pad while Back and A are held. The audio reply on stdin
        # tells it that the helper received every menu command on its separate socket.
        view = """
control = int(os.environ["CONKER_FRONT_FD"])
assert os.read(control, 64) == b"back"
for event in (b"open", b"volume 42", b"close"):
    os.write(control, event)
assert os.read(0, 1) == b""
"""
        audio = """
control = int(os.environ["CONKER_FRONT_FD"])
for event in (b"volume 35", b"drop", b"volume 42", b"resume"):
    assert os.read(control, 64) == event
os.write(0, b"ok")
"""
        # An inherited PORT_ option must not reach ordinary play: PORT_PICTURE_HASH without PORT_PICTURE=1 stops the
        # game at its first graphics task.
        game = """
assert "CONKER_FRONT_FD" not in os.environ
assert "PORT_PICTURE_HASH" not in os.environ
pad = int(os.environ["PORT_LIVE_PAD_FD"])
os.write(pad, bytes([1]))
assert os.read(pad, 4) == bytes(4)
assert os.read(int(os.environ["PORT_LIVE_AUDIO_FD"]), 2) == b"ok"
"""
        popen = subprocess.Popen
        launch = play["launch"]
        presenter = [str(play["PRESENTER"])]

        def start(command, **kwargs):
            if command == presenter:
                program = view
            elif command[0] == play["NATIVE"]:
                program = game
                self.assertEqual(len(kwargs["pass_fds"]), 4)  # pad, audio, the volumes (ordinary play), video
            elif command[0] == sys.executable:
                program = audio
            else:
                program = "raise SystemExit(1)"  # RT64 exits before readiness.
            return popen([sys.executable, "-c", "import os, signal\nsignal.alarm(5)\n" + program], **kwargs)

        xbox = Mock(handle=1)
        xbox.sample.return_value = (0x8000, 0, 0)
        xbox.sdl.SDL_GameControllerGetButton.return_value = 1
        args = SimpleNamespace(renderer="rt64", record=None, frames=None, fast=True, trace=False,
                               audio=True, rom=None)
        with patch.dict(launch.__globals__, require_game=Mock(), presenter_command=lambda *_: presenter), \
                patch.dict(os.environ, CONKER_FRONT_FD="stale", PORT_PICTURE_HASH="/stale/hash.bin"), \
                patch.object(subprocess, "Popen", start), \
                redirect_stderr(StringIO()) as report:
            status = launch(args, None, None, None, None, xbox, None, None, None,
                            render=["gpu"], recovering=False, stop_requested=None, volume=35)
        self.assertEqual(status, 0, report.getvalue())
        self.assertIn("polls=1 nonneutral=0", report.getvalue())

    def test_rt64_play_has_the_menu_and_the_saved_values(self):
        game = """
import os, socket
assert os.environ["CONKER_FULLSCREEN"] == "0"
menu = socket.socket(fileno=int(os.environ["CONKER_FRONT_FD"]))
os.write(int(os.environ["CONKER_READY_FD"]), b"1")
menu.sendall(b"open")
pad = int(os.environ["PORT_LIVE_PAD_FD"])
os.write(pad, bytes([1]))
got = [menu.recv(64) for _ in range(5)]
# The running sound comes last, because the file does not name it.
assert got == [b"set video.fullscreen=false", b"set audio.volume=35", b"set audio.enabled=true", b"pad 0", b"held"], got
menu.sendall(b"set audio.volume=42")
menu.sendall(b"close")
assert os.read(pad, 4) == bytes(4)  # The A that closed the menu does not reach the game.
assert menu.recv(64) == b"saved"
"""
        audio = """
control = int(os.environ["CONKER_FRONT_FD"])
for event in (b"volume 35", b"drop", b"volume 42", b"resume"):
    got = os.read(control, 64)
    assert got == event, got
while os.read(0, 65536):  # Like the real helper, until the game ends.
    pass
"""
        popen = subprocess.Popen
        launch = play["launch"]

        def start(command, **kwargs):
            if str(command[1]).endswith("live_audio.py"):
                command = [sys.executable, "-c", "import os, signal\nsignal.alarm(5)\n" + audio]
            return popen(command, **kwargs)

        xbox = Mock(handle=1)
        xbox.sample.return_value = (0x8000, 0, 0)
        xbox.sdl.SDL_GameControllerGetButton.return_value = 0
        args = SimpleNamespace(renderer="rt64", record=None, frames=None, fast=True, trace=False, audio=True,
                               rom="-cimport signal\nsignal.alarm(5)\n" + game)
        with tempfile.TemporaryDirectory() as work:
            presenter, log = Path(work) / "presenter", Path(work) / "log"
            presenter.write_text(f"""#!{sys.executable}
import sys
if sys.argv[1] == "--settings":
    print("[video]\\nfullscreen = false\\n[audio]\\nvolume = 35")
else:
    open({str(log)!r}, "a").write(" ".join(sys.argv[1:]) + "\\n")
""")
            presenter.chmod(0o755)
            with patch.dict(launch.__globals__, PLAY=Path(sys.executable), PRESENTER=presenter), \
                    patch.object(subprocess, "Popen", start), redirect_stderr(StringIO()) as report:
                status = launch(args, None, None, None, None, xbox, None, None, None,
                                render=None, recovering=False, stop_requested=None, volume=None)
            self.assertEqual(status, 0, report.getvalue())
            self.assertEqual(log.read_text(), "--set audio.volume=42\n")
        self.assertIn("polls=1 nonneutral=0", report.getvalue())
        self.assertNotIn("helper exited", report.getvalue())

    def test_saved_sound_choice(self):
        # The game's audio path and the sound helper run unless --no-audio, --silent or --fast turn them
        # off, also with Sound off. Ordinary play, also while it records by default, then starts the helper muted.
        # --record and a replay keep their fixed sound on.
        modes = dict(free=(None, False, None), default=("session", True, None), record=("session", False, None),
                     replay=(None, False, {"samples": []}))
        for saved in ("false", "true", None):
            for option in (None, True, False):
                for fast in (False, True):
                    for name, (record, default, replay) in modes.items():
                        with self.subTest(saved=saved, option=option, fast=fast, mode=name):
                            args = SimpleNamespace(audio=option, fast=fast, record=record, default_record=default)
                            values = {"audio.enabled": saved} if saved else {}
                            helper = option if option is not None else not fast
                            self.assertEqual(play["sound_on"](args, replay, values), helper)
                            self.assertEqual(play["sound_muted"](args, replay, values),
                                             helper and option is None and saved == "false" and
                                             name in ("free", "default"))

    def test_camera_changes_only_where_it_inverts(self):
        # A change of camera inversion in the menu acts in the same play as the saved value.
        # --record, --replay and --recover keep the fixed map.
        for args, acts in ((dict(), True), (dict(record="session", default_record=True), True),
                           (dict(record="session", default_record=False), False), (dict(replay="rec"), False),
                           (dict(recover="rec"), False)):
            with self.subTest(**args):
                self.assertIs(play["camera_play"](SimpleNamespace(**args)), acts)

    def test_only_the_record_option_has_no_rt64_menu(self):
        for record, default, menu in ((None, False, True), ("session", True, True), ("session", False, False)):
            env = {}
            with self.subTest(record=record, default=default), ExitStack() as channels:
                parent, child = play["menu_channel"](SimpleNamespace(record=record, default_record=default), env, channels)
                self.assertEqual((parent is not None, len(child), list(env)),
                                 (menu, int(menu), ["CONKER_FRONT_FD"] * menu))

    def test_unrecorded_window_close(self):
        # Run the launcher against SDL's event loop without Vulkan or a display.
        # The CI image lacks SDL, so model its SIGTERM handler there.
        program = """
import ctypes, os, signal
fd = int(os.environ["CONKER_READY_FD"])
try:
    sdl = ctypes.CDLL("libSDL2-2.0.so.0")
except OSError:
    if os.getenv("SDL_NO_SIGNAL_HANDLERS") != "1":
        signal.signal(signal.SIGTERM, lambda *_: os.write(fd, b"Q"))
else:
    assert sdl.SDL_Init(0x4000) == 0  # SDL_INIT_EVENTS
os.write(fd, b"1Q")
while True:
    signal.pause()
"""
        # A forced kill after Q must not look like a normal window close.
        killed = """
import os, signal
signal.signal(signal.SIGTERM, lambda *_: os.kill(os.getpid(), signal.SIGKILL))
os.write(int(os.environ["CONKER_READY_FD"]), b"1Q")
signal.pause()
"""
        launch = play["launch"]
        xbox = Mock(handle=None)
        xbox.controllers.return_value = {}
        children = []

        def start(*args, **kwargs):
            child = play["start_vulkan"](*args, **kwargs)
            children.append(child)
            return child

        for child, status, expected in ((program, -signal.SIGTERM, 0), (killed, -signal.SIGKILL, 1)):
            args = SimpleNamespace(renderer="rt64", record=None, frames=None, fast=True, trace=False,
                                   audio=False, rom="-c" + child)
            with self.subTest(status=status), redirect_stderr(StringIO()) as report, patch.dict(
                    launch.__globals__, PLAY=Path(sys.executable), PRESENTER=Path("missing"), start_vulkan=start), \
                    patch.dict(os.environ, SDL_NO_SIGNAL_HANDLERS="0"):
                before = time.monotonic()
                rc = launch(args, None, None, None, None, xbox, None, None, None,
                            render=None, recovering=False, stop_requested=None)
                elapsed = time.monotonic() - before
                self.assertLess(elapsed, 3, report.getvalue())
                self.assertEqual(rc, expected, report.getvalue())
                self.assertEqual(children.pop().returncode, status, report.getvalue())
                if expected:
                    self.assertIn(f"status {status}", report.getvalue())

    def test_missing_rt64_binary_selects_software(self):
        choose = play["select_renderer"]
        missing = Path(sys.executable) / "missing"
        for key in ("GPU", "NATIVE_RT64"):
            with self.subTest(key=key), patch.dict(choose.__globals__, NATIVE=Path(sys.executable),
                    GPU=Path(sys.executable), NATIVE_RT64=Path(sys.executable), PRESENTER=missing):
                choose.__globals__[key] = missing
                args = SimpleNamespace(renderer="rt64", pipe=True)
                with redirect_stderr(StringIO()) as report:
                    self.assertEqual(choose(args), play["presenter_command"]("software", "python"))
                self.assertEqual(args.renderer, "software")
                self.assertIn("N64 mode", report.getvalue())

    def test_launch_selection(self):
        choose = play["select_renderer"]
        with patch.dict(choose.__globals__, PLAY=Path(sys.executable), NATIVE_RT64=Path(sys.executable),
                        GPU=Path(sys.executable)):
            args = SimpleNamespace(renderer="rt64", pipe=False, rdp_words=False)
            self.assertIsNone(choose(args))
            args.rdp_words = True
            self.assertEqual(choose(args), [sys.executable])
            args.pipe, args.rdp_words = True, False
            self.assertEqual(choose(args), [sys.executable])

    def test_in_process_fallback_only_before_ready(self):
        launch = play["launch"]
        for started in (False, True):
            program = 'import os\nassert "PORT_LIVE_RDP_FD" not in os.environ\n'
            if started:
                program += 'os.write(int(os.environ["CONKER_READY_FD"]), b"1")\n'
            program += 'raise SystemExit(2)'
            args = SimpleNamespace(renderer="rt64", record=None, frames=1, fast=True, trace=False,
                                   audio=False, rom="-c" + program)
            xbox = Mock(handle=None)
            xbox.controllers.return_value = {}
            with self.subTest(started=started), redirect_stderr(StringIO()) as report, patch.dict(
                    launch.__globals__, PLAY=Path(sys.executable), NATIVE=Path("/bin/true"), PRESENTER=Path("missing"),
                    presenter_command=lambda *_: ["/bin/cat"]):
                rc = launch(args, None, None, None, None, xbox, None, None, None,
                            render=None, recovering=False, stop_requested=None)
                self.assertEqual(rc, int(started), report.getvalue())
                self.assertEqual(args.renderer, "rt64" if started else "software")
                self.assertEqual("N64 mode" in report.getvalue(), not started)

    def test_rt64_startup_precedes_game(self):
        start = play["start_renderer"]
        # The failed presenter never signals. Its replacement must get the original stream.
        ready = 'import os; os.write(int(os.environ["CONKER_READY_FD"]), b"1")'
        read = 'import sys; assert sys.stdin.buffer.read() == b"frame"'
        for program, mode in (("raise SystemExit(1)", "software"), (ready + "\n" + read, "rt64")):
            args = SimpleNamespace(renderer="rt64")
            with self.subTest(mode=mode), patch.dict(start.__globals__, NATIVE=Path(sys.executable),
                    presenter_command=lambda *_: [sys.executable, "-c", read]), redirect_stderr(StringIO()) as report:
                with ExitStack() as channels:
                    child, menu = start(args, [sys.executable, "-c", program], {}, (), channels,
                                        stdin=subprocess.PIPE)
                    channels.enter_context(child)
                    self.assertIsNone(menu)
                    child.communicate(b"frame", timeout=5)
                    self.assertEqual(child.returncode, 0)
                self.assertEqual(args.renderer, mode)
                self.assertEqual("N64 mode" in report.getvalue(), mode == "software")

    def test_software_selection(self):
        choose = play["presenter_command"]
        python = [sys.executable, play["ROOT"] / "port/tools/live_video.py"]
        with patch.dict(choose.__globals__, PRESENTER=Path(sys.executable)):
            self.assertEqual(choose("software", "auto"), [sys.executable])
            self.assertEqual(choose("software", "cpp"), [sys.executable])
            self.assertEqual(choose("software", "python"), python)
        with patch.dict(choose.__globals__, PRESENTER=Path(sys.executable) / "missing"):
            self.assertEqual(choose("software", "auto"), python)
            with self.assertRaisesRegex(ValueError, "port/front/build.sh"):
                choose("software", "cpp")
        with self.assertRaisesRegex(ValueError, "requires --renderer software"):
            choose("rt64", "python")


class RecordingStopTests(unittest.TestCase):
    def test_rt64_uses_the_native_game_with_camera_slots(self):
        with patch.dict(os.environ, {}, clear=True):
            launcher = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/play"))
        dev = launcher["ROOT"] / "port/build/dev"
        self.assertEqual(launcher["native_program"]("software"), dev / "conker")
        self.assertEqual(launcher["native_program"]("rt64"), dev / "conker-rt64")

    def test_native_overrides_are_per_renderer(self):
        dev = play["ROOT"] / "port/build/dev"
        with patch.dict(os.environ, {"CONKER_NATIVE": "/custom/conker"}, clear=True):
            choose = runpy.run_path(play["__file__"])["native_program"]
            self.assertEqual(choose("software"), Path("/custom/conker"))
            self.assertEqual(choose("rt64"), dev / "conker-rt64")
        with patch.dict(os.environ, {"CONKER_NATIVE_RT64": "/custom/conker-rt64"}, clear=True):
            choose = runpy.run_path(play["__file__"])["native_program"]
            self.assertEqual(choose("software"), dev / "conker")
            self.assertEqual(choose("rt64"), Path("/custom/conker-rt64"))

    def test_interrupt_while_reading_a_state_finishes_the_confirmed_pad(self):
        channel, xbox, renderer, journal = Mock(), Mock(), Mock(), Mock()
        renderer.poll.return_value = None
        xbox.sample.return_value = [0x8000, 0, 0]
        boundary = play["MOVIE_STATE"].pack(12, 5, 0, 0, 1, 2, 3)
        reads = iter((boundary, boundary[:3], boundary[3:], bytes(2048)))
        stopping = False

        def receive(size):
            nonlocal stopping
            data = next(reads)
            if len(data) == 3:
                stopping = True
            return data

        channel.recv.side_effect = receive
        samples, states, endpoint, final = play["movie_play"](
            SimpleNamespace(stop_after_pads=None), channel, renderer, xbox, None, None,
            journal, stop_requested=lambda: stopping)
        self.assertEqual(samples, [[[0x8000, 0, 0], None, None, None]])
        self.assertEqual(endpoint, {"pad_count": 1, "state": states[0]})
        self.assertEqual(final, bytes(2048))
        journal.boundary.assert_called_with(states[0], samples[0])
        channel.sendall.assert_called_with(b"\0")

    def launch(self, xbox, *, journal=None, replay=None, recovering=False):
        # Use real child processes and the launcher's sockets. The game double exits normally
        # only after a movie close, or after free play answers first absent and then attached.
        peer = """
import os, signal, struct
signal.alarm(5)
fd = int(os.environ["PORT_LIVE_PAD_FD"])
with os.fdopen(fd, "rb") as commands:
    if "PORT_LIVE_MOVIE" in os.environ:
        while True:
            # Version 6 (port/src/platform/cont.c): no device changes after the state.
            os.write(fd, bytes(28 + 2 * (int(os.environ["PORT_LIVE_MOVIE_VERSION"]) >= 6)))
            command = commands.read(1)
            if command == bytes(1):
                os.write(fd, bytes(2048))
                break
            words = 16 if os.environ.get("PORT_LIVE_PADS") else 4  # four words with a boot mask
            assert command == bytes([1]) and len(commands.read(words)) == words
    else:
        for word in (0xffffffff, 0x80000000):
            os.write(fd, bytes([1]))
            # Free play: port 1's word, and no controller on ports 2 to 4.
            assert commands.read(16) == struct.pack("<4I", word, *[0xffffffff] * 3)
"""
        children = []
        popen = subprocess.Popen

        def start(command, **kwargs):
            program = peer if command[0] == play["NATIVE"] else "import sys; sys.stdin.buffer.read()"
            child = popen([sys.executable, "-c", program], **kwargs)
            children.append(child)
            self.addCleanup(play["stop"], child)
            return child

        directory = Path("session") if journal or replay else None
        args = SimpleNamespace(record=directory if journal else None, stop_after_pads=100 if journal else None,
                               renderer="software", trace=False, frames=None, fast=True, audio=False, rom=None)
        report = StringIO()
        # A presenter that was built in this tree reports the settings from a child process of its own.
        with redirect_stderr(report), patch.object(subprocess, "Popen", start), \
                patch.dict(play["launch"].__globals__, PRESENTER=Path("missing")):
            status = play["launch"](args, directory, None, replay, bytes(2048), xbox, None, None, journal,
                                    render=play["presenter_command"]("software", "auto"),
                                    recovering=recovering, stop_requested=None)
        self.assertEqual([child.returncode for child in children], [0, 0], report.getvalue())
        return status, report.getvalue()

    def test_explicit_recording_fails_and_keeps_confirmed_reads_on_detach(self):
        xbox, journal = Mock(), Mock()
        pad = [0x8000, 0, 0]
        xbox.sample.side_effect = [pad] * 30 + [play["ControllerDisconnected"]("detached")]
        with patch.object(play["native_movie"], "save_session") as save:
            status, report = self.launch(xbox, journal=journal)
        self.assertEqual(status, 1)
        self.assertIn("disconnected", report)
        self.assertIn("30 confirmed reads", report)
        self.assertEqual([call.args[1] for call in journal.boundary.call_args_list],
                         [None] + [[pad, None, None, None]] * 30)
        save.assert_not_called()

    def test_last_controller_disappears_during_startup(self):
        xbox = Mock(handle=None, guid=None)
        xbox.controllers.return_value = {0: "pad"}

        def disappear(index):
            xbox.controllers.return_value = {}
            raise ValueError("no SDL game controllers found")

        xbox.open.side_effect = disappear
        xbox.reopen.side_effect = [None, "pad"]
        xbox.sample.return_value = (0x8000, 0, 0)
        status, report = self.launch(xbox)
        self.assertEqual(status, 0)
        self.assertIn("No controller at startup", report)
        self.assertIn("Controller 1 attached", report)

    def test_startup_keeps_selection_errors_and_requires_a_pad_for_explicit_recording(self):
        for controllers, journal in (({0: "pad", 1: "other"}, None), ({}, Mock())):
            with self.subTest(controllers=controllers):
                xbox = Mock(handle=None)
                xbox.controllers.return_value = controllers
                xbox.open.side_effect = ValueError("cannot open controller")
                with self.assertRaisesRegex(ValueError, "cannot open controller"):
                    self.launch(xbox, journal=journal)

    def test_removal_reports_any_state_mismatch_and_closes_playback(self):
        for recovering in (False, True):
            for level in (0, 1):
                with self.subTest(recovering=recovering, level=level):
                    replay = {"version": 1, "samples": [[0, 0, 0]],
                              "states": [play["movie_state"](level, 0, 0, 0, 0, 0, 0)]}
                    with patch.dict(play["launch"].__globals__, controller_removed=lambda sdl: True):
                        status, report = self.launch(Mock(), replay=replay, recovering=recovering)
                    self.assertEqual(status, 1)
                    self.assertIn("disconnected", report)
                    self.assertEqual("native state differs before pad 1" in report, level != 0, report)

    def test_default_play_without_a_pad_at_boot_can_attach_later(self):
        channel, xbox, renderer, journal = Mock(), Mock(), Mock(), Mock()
        xbox.handle = xbox.guid = None
        xbox.reopen.side_effect = [None, None, "pad"]
        xbox.sample.return_value = (0x8000, 42, -2)
        boundary = play["MOVIE_STATE"].pack(12, 5, 0, 0, 1, 2, 3)
        channel.recv.side_effect = [boundary] * 4 + [bytes(2048)]
        renderer.poll.side_effect = lambda: 0 if channel.recv.call_count >= 4 else None
        menu = Mock(settings=None)
        menu.free_word.side_effect = lambda pad, word: word if word == play["ABSENT_WORD"] else 0
        _, _, endpoint, _ = play["movie_play"](
            SimpleNamespace(stop_after_pads=None), channel, renderer, xbox, None, None, journal,
            stop_requested=lambda: False, play_on_after_disconnect=True, menu=menu)
        self.assertIsNone(endpoint)
        self.assertFalse(journal.boundary.called)
        self.assertEqual(menu.wait.call_count, 3)
        self.assertIs(menu.wait.call_args.args[0], xbox)
        menu.free_word.assert_called_with(xbox, 0x80002afe)
        # Version 7: four words a read, no controller on ports 2 to 4.
        absent = [0xffffffff] * 3
        self.assertEqual([call.args[0] for call in channel.sendall.call_args_list],
                         [struct.pack("<B4I", 1, 0xffffffff, *absent)] * 2 +
                         [struct.pack("<B4I", 1, 0, *absent), b"\0"])

    def test_replay_waits_before_command_and_keeps_recorded_input(self):
        channel, renderer, menu = Mock(), Mock(), Mock(settings=None)
        renderer.poll.return_value = None
        state = play["movie_state"](0, 0, 0, 0, 0, 0, 0)
        replay = dict(version=1, samples=[[0x8000, 42, -2]], states=[state], endpoint=dict(pad_count=1, state=state))
        channel.recv.side_effect = [bytes(28), bytes(28), bytes(2048)]
        waits = []

        def wait(xbox, stop_requested):
            self.assertIsNone(xbox)
            waits.append((channel.recv.call_count, channel.sendall.call_count))
            return True

        menu.wait.side_effect = wait
        play["movie_play"](SimpleNamespace(stop_after_pads=None), channel, renderer, None, None,
                           replay, stop_requested=None, menu=menu)
        self.assertEqual(waits, [(1, 0), (2, 1)])
        menu.free_word.assert_not_called()
        self.assertEqual([c.args[0] for c in channel.sendall.call_args_list],
                         [struct.pack("<BI", 1, 0x80002afe), b"\0"])

    def test_playback_closes_on_removal_without_opening_a_controller(self):
        try:
            xbox = play["Xbox"]()
        except OSError as exc:
            self.skipTest(f"virtual controller test requires host SDL2 ({exc})")
        if not hasattr(xbox.sdl, "SDL_JoystickAttachVirtual"):
            self.skipTest("SDL virtual controllers unavailable")
        test = play["VirtualPad"](xbox)
        self.addCleanup(test.close)
        self.assertIsNone(xbox.handle)
        self.assertFalse(play["controller_removed"](xbox.sdl))
        test.close()
        channel, renderer = Mock(), Mock()
        renderer.poll.return_value = None
        channel.recv.side_effect = [bytes(play["MOVIE_STATE"].size), bytes(2048)]
        replay = {"version": 1, "samples": [[0, 0, 0]], "states": [play["movie_state"](0, 0, 0, 0, 0, 0, 0)]}
        report = StringIO()
        with redirect_stderr(report):
            _, _, endpoint, _ = play["movie_play"](
                SimpleNamespace(stop_after_pads=None), channel, renderer, xbox, None,
                replay, stop_requested=None, replay_sdl=xbox.sdl)
        self.assertIsNone(xbox.handle)
        self.assertIn("disconnected", report.getvalue())
        self.assertIsNone(endpoint)
        channel.sendall.assert_called_once_with(b"\0")

    def recorded_pause(self, window, *, stopping=lambda: False, pads=6, opens_at=3):
        """Record with the menu of RT64 play. window(view) acts for the game's window at read opens_at, with the
        game stopped there. Return the recording, the commands that the game got and the calls of the saver."""
        # A goes down at read 2 and stays down over the pause. The menu itself takes sample 3 when it closes.
        sample = ([0x8000 * (n in (2, 3, 4, 6)), n, -n] for n in range(100))
        xbox = Mock(handle=1)
        xbox.sample.side_effect = lambda: next(sample)
        xbox.sdl.SDL_GameControllerGetButton.return_value = False
        renderer = Mock()
        renderer.poll.return_value = None
        settings = Mock(values={"audio.volume": "70"})
        settings.save.return_value = None
        received = []
        with play["socket_pair"]() as (parent, game), play["socket_pair"](messages=True) as (launcher, view):
            view.settimeout(5)
            game.settimeout(5)

            def run():
                for n in range(100):
                    if n == opens_at:
                        view.sendall(b"open")
                    game.sendall(play["MOVIE_STATE"].pack(12, 5, 0, 0, n, 0, 0))
                    if n == opens_at:
                        self.assertEqual(view.recv(64), b"set audio.volume=70")
                        self.assertEqual(view.recv(64), b"pad 0")
                        self.assertEqual(view.recv(64), b"held")
                        game.settimeout(.05)
                        with self.assertRaises(TimeoutError):
                            game.recv(1)  # the pause holds the game
                        game.settimeout(5)
                        window(view)
                    received.append(game.recv(17))  # four words a read (version 7)
                    if received[-1] == b"\0":
                        game.sendall(bytes(2048))
                        return

            menu = play["MenuControl"](launcher, renderer=renderer, settings=settings)
            self.addCleanup(menu.stop_watching)
            errors = []
            with patch.object(threading, "excepthook", lambda hook: errors.append(hook.exc_value)):
                thread = threading.Thread(target=run, daemon=True)
                thread.start()
                # The launcher runs in a thread too, so that a launcher that never ends fails the test in time.
                # Leaving the with block closes the sockets, and that ends both threads.
                recorded = []
                launcher_thread = threading.Thread(target=lambda: recorded.append(play["movie_play"](
                    SimpleNamespace(stop_after_pads=pads), parent, renderer, xbox, None, None,
                    stop_requested=stopping, play_on_after_disconnect=True, menu=menu)), daemon=True)
                launcher_thread.start()
                launcher_thread.join(10)
                thread.join(5)
                self.assertFalse(launcher_thread.is_alive(), "the launcher did not end")
        self.assertEqual(errors, [])
        return recorded[0], received, settings

    def test_a_pause_in_an_automatic_recording_adds_no_sample(self):
        (samples, states, endpoint, final), received, _ = self.recorded_pause(lambda view: view.sendall(b"close"))
        # Sample 4 has the stick of the player, but not the A that is still down. Sample 6 is a new press.
        self.assertEqual(samples, [[[0x8000 * (n in (2, 6)), n, -n], None, None, None] for n in (0, 1, 2, 4, 5, 6)])
        self.assertEqual([state["player"][0] for state in states], list(range(6)))
        self.assertEqual((endpoint["pad_count"], final), (6, bytes(2048)))
        # The movie holds exactly what the game got.
        self.assertEqual(received, [struct.pack("<B4I", 1, b << 16 | (x & 255) << 8 | y & 255, *[0xffffffff] * 3)
                                    for (b, x, y), *_ in samples] + [b"\0"])

    def test_quit_and_ctrl_c_in_the_pause_keep_the_recording(self):
        stopped = []
        for window in (lambda view: view.sendall(b"quit"), lambda view: stopped.append(True)):
            (samples, _, endpoint, final), received, settings = self.recorded_pause(
                window, stopping=lambda: bool(stopped), pads=50)
            self.assertEqual((len(samples), endpoint["pad_count"], final), (3, 3, bytes(2048)))
            self.assertEqual(received[-1], b"\0")
            settings.save.assert_called()

    def test_record_option_does_not_open_the_menu(self):
        menu = Mock()
        channel, xbox, renderer = Mock(), Mock(), Mock()
        renderer.poll.return_value = None
        xbox.sample.return_value = [0x8000, 0, 0]
        boundary = play["MOVIE_STATE"].pack(12, 5, 0, 0, 1, 2, 3)
        channel.recv.side_effect = [boundary, boundary, bytes(2048)]
        samples, *_ = play["movie_play"](SimpleNamespace(stop_after_pads=1), channel, renderer, xbox, None, None,
                                         stop_requested=lambda: False, menu=menu)
        self.assertEqual(samples, [[[0x8000, 0, 0], None, None, None]])
        menu.wait.assert_not_called()
        menu.free_word.assert_not_called()

    def test_a_detach_in_a_default_recording_ends_it_and_play_goes_on(self):
        channel, xbox, renderer, journal = Mock(), Mock(), Mock(), Mock()
        xbox.guid = "pad"
        xbox.sample.side_effect = [[0x8000, 0, 0], play["ControllerDisconnected"]("detached")]
        xbox.reopen.return_value = None
        boundary = play["MOVIE_STATE"].pack(12, 5, 0, 0, 1, 2, 3)
        reads = iter((boundary, boundary, boundary, boundary, bytes(2048)))
        received = 0

        def receive(size):
            nonlocal received
            received += 1
            return next(reads)

        # The window closes at the fourth game boundary.
        renderer.poll.side_effect = lambda: 0 if received >= 4 else None
        channel.recv.side_effect = receive
        recording_ended = Mock()
        menu = Mock(settings=None)
        menu.free_word.side_effect = lambda pad, word: word
        samples, states, endpoint, final = play["movie_play"](
            SimpleNamespace(stop_after_pads=None), channel, renderer, xbox, None, None, journal,
            stop_requested=lambda: False, play_on_after_disconnect=True, recording_ended=recording_ended, menu=menu)
        recording_ended.assert_called_once_with()
        menu.wait.assert_called_once()
        self.assertIs(menu.wait.call_args.args[0], xbox)
        menu.free_word.assert_called_once_with(xbox, play["ABSENT_WORD"])
        self.assertEqual((samples, endpoint, final), ([[[0x8000, 0, 0], None, None, None]], None, bytes(2048)))
        # The journal keeps the confirmed read and the boundary after it, and nothing of the unrecorded play.
        self.assertEqual(journal.boundary.call_count, 2)
        none = [play["ABSENT_WORD"]] * 3
        absent = struct.pack("<B4I", 1, play["ABSENT_WORD"], *none)
        self.assertEqual([c.args[0] for c in channel.sendall.call_args_list],
                         [struct.pack("<B4I", 1, 0x8000 << 16, *none), absent, absent, b"\0"])

    def test_ordinary_play_records_to_a_new_dated_directory(self):
        def options(**given):
            values = dict(record=None, replay=None, recover=None, no_record=False, controllers=False, frames=None)
            values.update(given)
            return SimpleNamespace(**values)

        with tempfile.TemporaryDirectory() as work:
            base = Path(work)
            args = options()
            play["choose_default_recording"](args, base)
            self.assertTrue(args.default_record)
            self.assertEqual(args.record, base)  # run() makes the dated directory under it
            for given in (dict(no_record=True), dict(frames=10), dict(controllers=True),
                          dict(record=base / "mine"), dict(replay=base / "movie.json"), dict(recover=base / "x")):
                args = options(**given)
                play["choose_default_recording"](args, base)
                self.assertFalse(args.default_record, given)
                self.assertEqual(args.record, given.get("record"))
            # Record sessions is off. An option is stronger than the row.
            for given, records in ({}, False), (dict(stop_after_pads=9), True), (dict(record=base / "mine"), False):
                args = options(**given)
                play["choose_default_recording"](args, base, lambda: False)
                self.assertEqual((args.default_record, args.recording_off), (records, not given), given)
            now = datetime(2026, 12, 14, 9, 30, 5)
            sessions = base / "play-sessions"
            first = play["new_session"](sessions, now)
            (sessions / "20261214-093005-2").mkdir()
            third = play["new_session"](sessions, now)
            self.assertEqual((first, third), (sessions / "20261214-093005", sessions / "20261214-093005-3"))
            self.assertTrue(first.is_dir() and third.is_dir())

    def test_launchers_that_start_in_the_same_second_get_two_directories(self):
        now = datetime(2026, 12, 14, 9, 30, 5)
        with tempfile.TemporaryDirectory() as work:
            base = Path(work)
            made = []
            barrier = threading.Barrier(8)

            def launch():
                barrier.wait()
                made.append(play["new_session"](base, now))

            threads = [threading.Thread(target=launch) for _ in range(8)]
            for thread in threads:
                thread.start()
            for thread in threads:
                thread.join()
            self.assertEqual(len(set(made)), 8)
            self.assertTrue(all(path.is_dir() for path in made))

    def test_reads_are_kept_packed_and_unpacked_at_close(self):
        state = play["MOVIE_STATE"].pack(12, 5, 3, 1, 1.5, -2.25, 3.0)
        reads = state + struct.pack("<I", 0x8000B050) + state + struct.pack("<I", 0)
        samples, states = play["unpack_reads"](reads, 3)
        self.assertEqual(samples, [[0x8000, -80, 80], [0, 0, 0]])
        # Version 6 keeps one word a read.
        self.assertEqual(play["unpack_reads"](reads, 6)[0], [[0x8000, -80, 80], [0, 0, 0]])
        # Version 7: four words a read, None for a port that does not answer.
        four = state + struct.pack("<4I", 0x8000B050, 0xffffffff, 0x10000000, 0xffffffff)
        self.assertEqual(play["unpack_reads"](four, 7)[0], [[[0x8000, -80, 80], None, [0x1000, 0, 0], None]])
        self.assertEqual(states[0], dict(level=12, checkpoint_spawn=5, frontend=3, cutscene=1,
                                         player=[1.5, -2.25, 3.0]))

    def test_an_empty_default_session_is_removed(self):
        with tempfile.TemporaryDirectory() as work:
            empty, kept = Path(work) / "empty", Path(work) / "kept"
            for directory in (empty, kept):
                directory.mkdir()
                (directory / "start.eep").write_bytes(bytes(2048))
                (directory / "native-partial.jsonl").write_bytes(b"{}\n")
            (kept / "notes.txt").write_text("mine")
            play["discard_empty_session"](empty)
            play["discard_empty_session"](kept)
            self.assertFalse(empty.exists())
            self.assertEqual(sorted(p.name for p in kept.iterdir()), ["notes.txt"])

    def test_second_interrupt_aborts_receive_without_a_new_boundary(self):
        channel, renderer = Mock(), Mock()
        renderer.poll.return_value = None
        previous = signal.getsignal(signal.SIGINT)
        with self.assertRaises(KeyboardInterrupt), play["recording_interrupts"]() as stopping:
            def receive(size):
                if channel.recv.call_count > 2:
                    self.fail("second interrupt left the recorder waiting")
                signal.raise_signal(signal.SIGINT)
                self.assertTrue(stopping())
                raise TimeoutError

            channel.recv.side_effect = receive
            play["receive"](channel, play["MOVIE_STATE"].size, renderer)

        self.assertEqual(channel.recv.call_count, 2)
        self.assertIs(signal.getsignal(signal.SIGINT), previous)
