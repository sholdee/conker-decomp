"""Exercise the launcher boundary with no game socket or controller device."""
from contextlib import redirect_stderr
from io import StringIO
import os
from pathlib import Path
import socket
import sys
import threading
import time
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "oracle"))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import front_control  # noqa: E402
from front_control import MenuControl, SavedSettings, preferences  # noqa: E402
from live_movie import ABSENT_WORD, ControllerDisconnected  # noqa: E402

PRESENTER = Path(sys.executable)  # Any file. The tests replace its runs.
WAIT = 30  # Seconds until a missing answer is a failure. A busy machine can take more than 3.


class LauncherTest(unittest.TestCase):
    @patch("front_control.subprocess.check_output",
           return_value="[video]\nrenderer = software\n[audio]\nenabled = false\nvolume = 37\n")
    def test_precedence(self, query):
        def options(**overrides):
            defaults = dict(renderer=None, audio=None, record=None, replay=None, recover=None, fast=False)
            args = SimpleNamespace(**(defaults | overrides))
            self.assertEqual(preferences("presenter", args), 37)
            return args.renderer, args.audio

        self.assertEqual(options(), ("software", None))  # play chooses the sound (sound_on)
        self.assertEqual(options(renderer="rt64", audio=True), ("rt64", True))
        self.assertEqual(options(fast=True), ("software", None))
        for mode in ("record", "replay", "recover"):
            self.assertEqual(options(**{mode: "movie"}), (None, None))

    def test_record_sessions(self):
        """Python play is never a release, so only a saved false stops the recording."""
        for text, records in (("[menu]\nrecord_sessions = false\n", False), ("[menu]\nrecord_sessions = true\n", True),
                              ("[menu]\nrecord_sessions = default\n", True), ("", True), ("no settings", True)):
            with self.subTest(text), patch("front_control.subprocess.check_output", return_value=text):
                self.assertEqual(front_control.record_sessions(PRESENTER, SimpleNamespace()), records)
        self.assertTrue(front_control.record_sessions(Path("/no/presenter"), SimpleNamespace()))

    def pair(self):
        pair = socket.socketpair(type=socket.SOCK_SEQPACKET)
        for end in pair:
            self.addCleanup(end.close)
            end.settimeout(WAIT)
        return pair

    def resume(self, buttons):
        launcher, view = self.pair()
        menu = MenuControl(launcher)
        xbox = Mock(handle=1)
        xbox.sdl.SDL_GameControllerGetButton.return_value = False
        xbox.sample.return_value = (buttons, 0, 0)
        view.sendall(b"open")
        view.sendall(b"close")
        self.assertTrue(menu.wait(xbox))
        return menu, xbox

    def test_press_before_first_read_after_escape(self):
        menu, xbox = self.resume(0)
        self.assertEqual(menu.free_word(xbox, 0x80000000), 0x80000000)

    def test_free_play_drains_motion_even_without_a_pause(self):
        launcher, _ = self.pair()
        menu = MenuControl(launcher)
        xbox = Mock(handle=1)
        xbox.sdl.SDL_GameControllerGetButton.return_value = False
        for _ in range(2):
            self.assertTrue(menu.wait(xbox))
            self.assertEqual(menu.free_word(xbox, 0x5010), 0x5010)
            xbox.sdl.SDL_FlushEvents.assert_called_once()
            first, last = xbox.sdl.SDL_FlushEvents.call_args.args
            self.assertLessEqual(first, 0x600)  # SDL_JOYAXISMOTION
            self.assertGreaterEqual(last, 0x650)  # SDL_CONTROLLERAXISMOTION
            xbox.sdl.SDL_FlushEvents.reset_mock()

    def test_key_messages_are_left_to_the_native_launcher(self):
        # Python play reads one controller: the window's keyboard messages (launcher/keyboard.h) are taken and left.
        launcher, view = self.pair()
        menu = MenuControl(launcher)
        xbox = Mock(handle=1)
        xbox.sdl.SDL_GameControllerGetButton.return_value = False
        for message in (b"key 44 1", b"mouse 3 1", b"keys clear", b"key 44 0"):
            view.sendall(message)
        self.assertTrue(menu.wait(xbox))
        self.assertEqual(menu.free_word(xbox, 0x5010), 0x5010)
        view.sendall(b"keyboard")
        with self.assertRaisesRegex(ValueError, "Unrecognized menu command"):
            menu.wait(xbox)

    def test_control_changes_of_n64_mode_are_left(self):
        # The menu of N64 mode saved a change of the controls itself and tells the launcher. Python play keeps the
        # fixed map, so it takes the message and leaves it. Any other "set" is still unknown there.
        launcher, view = self.pair()
        menu = MenuControl(launcher)
        xbox = Mock(handle=1)
        xbox.sdl.SDL_GameControllerGetButton.return_value = False
        view.sendall(b"set player1.a=x")
        self.assertTrue(menu.wait(xbox))
        view.sendall(b"set video.widescreen=true")
        with self.assertRaisesRegex(ValueError, "Unrecognized menu command"):
            menu.wait(xbox)

    def test_recording_without_a_pause_takes_the_key_messages(self):
        # N64 mode records with no menu, and its window still sends keys. drain() takes them
        # without a pause, a Back or an answer, and stops at the end of the channel.
        launcher, view = self.pair()
        menu = MenuControl(launcher)
        for message in (b"key 44 1", b"mouse 3 1", b"keys clear", b"key 44 0"):
            view.sendall(message)
        menu.drain()
        self.assertFalse(front_control.oschannel.readable(launcher, 0))
        view.settimeout(0)
        with self.assertRaises(BlockingIOError):
            view.recv(64)  # nothing sent to the window
        view.sendall(b"open")
        with self.assertRaisesRegex(ValueError, "Unrecognized menu command"):
            menu.drain()
        view.close()
        menu.drain()  # the end: the next read of the game reports it

    def test_resume_releases_each_button_separately(self):
        menu, xbox = self.resume(0xa000)  # A and Z
        # A comes up and B goes down while Z remains down. Keep the stick too.
        self.assertEqual(menu.free_word(xbox, 0x60005010), 0x40005010)
        self.assertEqual(menu.free_word(xbox, 0xe0000000), 0xc0000000)
        self.assertEqual(menu.free_word(xbox, 0x80000000), 0x80000000)
        self.assertEqual(menu.free_word(xbox, 0xa0000000), 0xa0000000)

    def test_release_waits_for_mapped_buttons(self):
        # Left trigger (Z) and all four C directions come from axes.
        for word in (0x20000000, 0x00010000, 0x00020000, 0x00040000, 0x00080000):
            with self.subTest(word=hex(word)):
                menu, xbox = self.resume(word >> 16)
                self.assertEqual(menu.free_word(xbox, word), 0)
                self.assertEqual(menu.free_word(xbox, word), 0)
                self.assertEqual(menu.free_word(xbox, 0x5010), 0x5010)  # Left stick only.
                self.assertEqual(menu.free_word(xbox, word), word)

    def test_release_preserves_disconnected_word(self):
        menu, xbox = self.resume(0x8000)
        self.assertEqual(menu.free_word(xbox, ABSENT_WORD), ABSENT_WORD)
        self.assertEqual(menu.free_word(xbox, 0x80000000), 0x80000000)

    def test_disconnect_at_resume(self):
        launcher, view = self.pair()
        menu = MenuControl(launcher)
        xbox = Mock(handle=1)
        xbox.sdl.SDL_GameControllerGetButton.return_value = False
        xbox.sample.side_effect = ControllerDisconnected()
        view.sendall(b"close")
        self.assertTrue(menu.wait(xbox))
        self.assertEqual(menu.free_word(xbox, ABSENT_WORD), ABSENT_WORD)

    def test_stalled_audio_cannot_block_quit(self):
        launcher, view = self.pair()
        helper, sound = self.pair()
        helper.setblocking(True)
        menu = MenuControl(launcher, helper)
        timeout = helper.gettimeout()
        helper.setblocking(False)
        with self.assertRaises(BlockingIOError):
            while True:
                os.write(helper.fileno(), b"volume 10")
        helper.settimeout(timeout)
        view.sendall(b"volume 20")
        view.sendall(b"quit")
        reply = []
        reader = threading.Thread(target=lambda: reply.append(menu.wait()), daemon=True)
        with redirect_stderr(StringIO()) as report:
            reader.start()
            reader.join(1)
            try:
                self.assertEqual(reply, [False])
                self.assertIn("audio", report.getvalue().lower())
            finally:
                sound.close()
                reader.join(1)

    def test_pause_release_and_stop(self):
        for replay in (False, True):
            launcher, view = self.pair()
            helper, sound = self.pair()
            menu = MenuControl(launcher, helper, replay=replay, volume=70)
            self.assertEqual(sound.recv(64), b"volume 70")
            view.sendall(b"open")
            reply = []
            xbox = Mock(handle=1)
            xbox.sdl.SDL_GameControllerGetButton.return_value = False
            xbox.sample.return_value = (0x8000, 0, 0)
            reader = threading.Thread(target=lambda: reply.append(menu.wait(None if replay else xbox)), daemon=True)
            reader.start()
            self.assertEqual(sound.recv(64), b"keep" if replay else b"drop")
            view.sendall(b"volume 40")
            self.assertEqual(sound.recv(64), b"volume 40")
            # Sound at once: the menu of N64 mode saved the file itself, and the helper mutes.
            view.sendall(b"set audio.enabled=false")
            self.assertEqual(sound.recv(64), b"mute")
            view.sendall(b"set audio.enabled=true")
            self.assertEqual(sound.recv(64), b"unmute")
            # Camera inversion at once: the menu of N64 mode saved the file itself. The launcher swaps
            # from the next pad on.
            self.assertIsNone(menu.camera)
            # The launcher reads the messages in order, so the reply to a volume line comes after the camera line.
            view.sendall(b"set input.invert_camera_x=true")
            view.sendall(b"volume 41")
            self.assertEqual(sound.recv(64), b"volume 41")
            self.assertTrue(menu.camera)
            view.sendall(b"set input.invert_camera_x=false")
            view.sendall(b"volume 42")
            self.assertEqual(sound.recv(64), b"volume 42")
            self.assertIs(menu.camera, False)
            self.assertEqual(reply, [])
            view.sendall(b"close")
            reader.join(2)
            self.assertEqual(reply, [True])
            self.assertEqual(sound.recv(64), b"resume")
            self.assertEqual(menu.free_word(xbox, 0x80000000), 0x80000000 if replay else 0)
            self.assertEqual(menu.free_word(xbox, 0), 0)
            self.assertEqual(menu.free_word(xbox, 0x80000000), 0x80000000)
            view.sendall(b"stop" if replay else b"quit")
            self.assertFalse(menu.wait())

    def test_back_at_boundary(self):
        launcher, view = self.pair()
        menu = MenuControl(launcher)
        sdl = Mock()
        sdl.SDL_GameControllerGetButton.side_effect = lambda _, i: i == 4
        xbox = SimpleNamespace(handle=1, sdl=sdl, sample=lambda: (0, 0, 0))
        reader = threading.Thread(target=menu.wait, args=(xbox,), daemon=True)
        reader.start()
        self.assertEqual(view.recv(64), b"back")
        view.sendall(b"open")
        view.sendall(b"close")
        reader.join(2)
        self.assertFalse(reader.is_alive())
        self.assertTrue(menu.wait(xbox))  # A held Back button cannot reopen the menu.
        view.close()
        renderer = Mock()
        renderer.wait.return_value = 0
        self.assertFalse(MenuControl(launcher, renderer=renderer).wait(xbox))  # Back races a window close.

    def test_menu_of_n64_mode_gets_the_buttons_of_the_controller(self):
        # The presenter's own first SDL controller can be another player's, so the presenter's
        # menu takes the launcher's controller, as the game window's menu does: "pad" and "held" after "open".
        launcher, view = self.pair()
        menu = MenuControl(launcher)
        pressed = {0}  # A, down since before the pause
        xbox = Mock(handle=1)
        xbox.sdl.SDL_GameControllerGetButton.side_effect = lambda _, i: i in pressed
        xbox.sample.return_value = (0, 0, 0)
        view.sendall(b"open")
        reply = []
        reader = threading.Thread(target=lambda: reply.append(menu.wait(xbox)), daemon=True)
        reader.start()
        self.assertEqual(view.recv(64), b"pad 1")
        self.assertEqual(view.recv(64), b"held")
        pressed.add(12)
        self.assertEqual(view.recv(64), b"pad 1001")
        view.sendall(b"close")
        reader.join(WAIT)
        self.assertEqual(reply, [True])

    def test_open_menu_keeps_port_1_after_each_update(self):
        # The open menu calls port1 (ReconnectingPad.poll) on each pass, and only then.
        launcher, view = self.pair()
        menu = MenuControl(launcher)
        xbox = Mock(handle=1)
        xbox.sdl.SDL_GameControllerGetButton.return_value = False
        xbox.sample.return_value = (0, 0, 0)
        polls = []
        self.assertTrue(menu.wait(xbox, port1=lambda: polls.append(1)))
        self.assertEqual(polls, [])  # no pause, no poll
        view.sendall(b"open")
        reply = []
        reader = threading.Thread(target=lambda: reply.append(menu.wait(xbox, port1=lambda: polls.append(1))),
                                  daemon=True)
        reader.start()
        self.assertEqual(view.recv(64), b"pad 0")
        self.assertEqual(view.recv(64), b"held")
        deadline = time.monotonic() + WAIT
        while len(polls) < 3 and time.monotonic() < deadline:
            time.sleep(.01)
        self.assertGreaterEqual(len(polls), 3)
        view.sendall(b"close")
        reader.join(WAIT)
        self.assertEqual(reply, [True])
        self.assertEqual(MenuControl(self.pair()[0], replay=True).wait(None, port1=lambda: polls.append(1)), True)

    def test_stop_request_while_back_waits(self):
        launcher, view = self.pair()
        xbox = Mock(handle=1)
        xbox.sdl.SDL_GameControllerGetButton.side_effect = lambda _, i: i == 4
        reply, stopping = [], []
        menu = MenuControl(launcher)
        reader = threading.Thread(target=lambda: reply.append(menu.wait(xbox, lambda: bool(stopping))), daemon=True)
        reader.start()
        self.assertEqual(view.recv(64), b"back")  # The window does not answer.
        stopping.append(True)
        reader.join(WAIT)
        self.assertEqual(reply, [False])

    def saved(self, *statuses, stored="[video]\nrenderer = rt64\nwidescreen = false\n[audio]\nvolume = 70\n"):
        """Settings whose presenter program is a stand-in. It returns these statuses for --set."""
        with patch("front_control.subprocess.check_output", return_value=stored):
            settings = SavedSettings(PRESENTER, SimpleNamespace())
        saver = patch("front_control.subprocess.run", side_effect=[SimpleNamespace(returncode=n) for n in statuses])
        self.saver = saver.start()
        self.addCleanup(saver.stop)
        return settings

    def open(self, settings, xbox=None, **options):
        """Open the menu of RT64 play. Return the window's end, the sound's end and the running wait()."""
        launcher, view = self.pair()
        helper, sound = self.pair()
        self.renderer = Mock()
        self.renderer.poll.return_value = None
        menu = MenuControl(launcher, helper, renderer=self.renderer, volume=70, settings=settings)
        self.addCleanup(menu.stop_watching)
        view.sendall(b"open")
        self.reply = []
        self.pad_at_open = 0
        if xbox is not None:
            self.pad_at_open = sum(1 << i for i in front_control.PANEL_BUTTONS
                                   if xbox.sdl.SDL_GameControllerGetButton(xbox.handle, i))

        def run():
            try:
                self.reply.append(menu.wait(xbox, **options))
            except ConnectionError as error:
                self.reply.append(str(error))

        reader = threading.Thread(target=run, daemon=True)
        self.addCleanup(reader.join, WAIT)
        reader.start()
        self.assertEqual([sound.recv(64), sound.recv(64)], [b"volume 70", b"drop"])
        for key, value in settings.values.items():
            self.assertEqual(view.recv(64).decode(), f"set {key}={value}")
        # The window gets the pad of this moment before "held", so it has its start when the menu opens.
        self.assertEqual(view.recv(64), b"pad %x" % self.pad_at_open)
        self.assertEqual(view.recv(64), b"held")
        return view, sound, reader

    def test_menu_in_the_game_window(self):
        settings = self.saved(0, 0, 1, 0)
        pressed = set()
        xbox = Mock(handle=1)
        xbox.sdl.SDL_GameControllerGetButton.side_effect = lambda _, i: i in pressed
        xbox.sample.return_value = (0, 0, 0)
        view, sound, reader = self.open(settings, xbox)
        # Down on the directional pad and both shoulder buttons (the pages), and X and Start, which the menu
        # does not use.
        pressed.update((12, 9, 10, 2, 6))
        self.assertEqual(view.recv(64), b"pad 1600")
        pressed.clear()
        self.assertEqual(view.recv(64), b"pad 0")
        # A moving slider changes the sound at each step, and the file once.
        for volume in (60, 50, 40):
            view.sendall(b"set audio.volume=%d" % volume)
        self.assertEqual([sound.recv(64) for _ in range(3)], [b"volume 60", b"volume 50", b"volume 40"])
        self.assertEqual(view.recv(64), b"saved")
        self.assertEqual(self.saver.call_args.args[0], [PRESENTER, "--set", "audio.volume=40"])
        # Sound at once: the helper mutes, and the file keeps the choice.
        view.sendall(b"set audio.enabled=false")
        self.assertEqual(sound.recv(64), b"mute")
        self.assertEqual(view.recv(64), b"saved")
        self.assertEqual(self.saver.call_args.args[0], [PRESENTER, "--set", "audio.enabled=false"])
        # A failure is reported once. The next change tries the file again with both.
        view.sendall(b"set video.widescreen=true")
        self.assertEqual(view.recv(64), b"unsaved")
        view.settimeout(.1)
        with self.assertRaises(TimeoutError):
            view.recv(64)
        self.assertEqual(self.saver.call_count, 3)
        view.sendall(b"set video.renderer=software")
        view.sendall(b"close")  # The change still reaches the file.
        reader.join(WAIT)
        self.assertEqual(self.reply, [True])
        self.assertEqual(self.saver.call_args.args[0],
                         [PRESENTER, "--set", "video.widescreen=true", "video.renderer=software"])
        self.assertEqual(sound.recv(64), b"resume")
        self.assertEqual(settings.values, {"video.renderer": "software", "video.widescreen": "true",
                                           "audio.volume": "40", "audio.enabled": "false"})

    def test_a_button_down_at_the_open_is_the_start_of_the_window(self):
        pressed = {0}  # A, from the press that the game got before the pause
        xbox = Mock(handle=1)
        xbox.sdl.SDL_GameControllerGetButton.side_effect = lambda _, i: i in pressed
        xbox.sample.return_value = (0, 0, 0)
        view, _, reader = self.open(self.saved(), xbox)
        self.assertEqual(self.pad_at_open, 1)
        pressed.add(12)
        self.assertEqual(view.recv(64), b"pad 1001")
        view.sendall(b"close")
        reader.join(WAIT)
        self.assertEqual(self.reply, [True])

    def test_back_works_again_after_the_window_ignored_it(self):
        pressed = set()
        xbox = Mock(handle=1)
        xbox.sdl.SDL_GameControllerGetButton.side_effect = lambda _, i: i in pressed
        xbox.sample.return_value = (0, 0, 0)
        view, _, reader = self.open(self.saved(), xbox)
        # The window still opens the menu, so it ignores the first Back. The next press must reach it.
        for _ in range(2):
            pressed.add(4)
            self.assertEqual(view.recv(64), b"back")
            time.sleep(.1)
            pressed.discard(4)
            time.sleep(.1)
        view.sendall(b"close")
        reader.join(WAIT)
        self.assertEqual(self.reply, [True])

    def test_menu_in_the_game_window_ends(self):
        for name, status, reply in (("quit", None, False), ("stop request", None, False), ("window closed", 0, False),
                                    ("game failed", 3, "The game ended with status 3 while its menu was open")):
            with self.subTest(name):
                stopping = []
                settings = self.saved(0)
                view, _, reader = self.open(settings, stop_requested=lambda: bool(stopping))
                view.sendall(b"set video.widescreen=true")
                if name == "quit":
                    view.sendall(b"quit")
                elif name == "stop request":
                    stopping.append(True)
                self.renderer.poll.return_value = status
                reader.join(WAIT)
                self.assertEqual(self.reply, [reply])
                self.assertEqual(self.saver.call_count, 1)

    def test_stop_request_reads_the_changes_that_wait(self):
        # The window sent changes just before the stop request. The launcher reads all of them before it ends the
        # pause, so the file gets the last one. Here the changes are in the channel before the reader sees the
        # request, every time.
        window = []

        def stop_requested():
            if not window:
                return False
            if window[0] is not None:
                for volume in (60, 50, 40):
                    window[0].sendall(b"set audio.volume=%d" % volume)
                window[0] = None
            return True

        view, sound, reader = self.open(self.saved(0), stop_requested=stop_requested)
        window.append(view)
        reader.join(WAIT)
        self.assertEqual(self.reply, [False])
        self.assertEqual(self.saver.call_count, 1)
        self.assertEqual(self.saver.call_args.args[0], [PRESENTER, "--set", "audio.volume=40"])
        self.assertEqual([sound.recv(64) for _ in range(3)], [b"volume 60", b"volume 50", b"volume 40"])

    def test_stop_request_reads_a_close_that_waits(self):
        # The window closed the menu just before the stop request. The launcher reads the close, so the game resumes
        # with its sound, wait() returns True, and the caller then sees the stop request itself (tools/play).
        window = []

        def stop_requested():
            if not window:
                return False
            if window[0] is not None:
                window[0].sendall(b"set audio.volume=33")
                window[0].sendall(b"close")
                window[0] = None
            return True

        view, sound, reader = self.open(self.saved(0), stop_requested=stop_requested)
        window.append(view)
        reader.join(WAIT)
        self.assertEqual(self.reply, [True])
        self.assertEqual(self.saver.call_count, 1)
        self.assertEqual(self.saver.call_args.args[0], [PRESENTER, "--set", "audio.volume=33"])
        self.assertEqual([sound.recv(64), sound.recv(64)], [b"volume 33", b"resume"])

    def test_stop_request_ends_a_steady_stream_of_changes(self):
        # A window that sends a change every few milliseconds cannot hold the pause open after a stop request.
        stopping, done = [], threading.Event()
        view, _, reader = self.open(self.saved(*[0] * 2000), stop_requested=lambda: bool(stopping))

        def write():
            values = ("true", "false")
            n = 0
            while not done.is_set():
                try:
                    view.sendall(b"set video.widescreen=%s" % values[n % 2].encode())
                except OSError:
                    return
                n += 1
                time.sleep(.004)

        writer = threading.Thread(target=write, daemon=True)
        writer.start()
        self.addCleanup(writer.join, WAIT)
        self.addCleanup(done.set)
        time.sleep(.2)
        start = time.monotonic()
        stopping.append(True)
        reader.join(WAIT)
        elapsed = time.monotonic() - start
        done.set()
        self.assertEqual(self.reply, [False])
        self.assertLess(elapsed, 1)

    def test_an_ended_game_reads_the_changes_that_wait(self):
        # The same for a change that comes between the empty read and the game's end.
        for status, reply in ((0, False), (3, "The game ended with status 3 while its menu was open")):
            with self.subTest(status=status):
                view, _, reader = self.open(self.saved(0))
                sent = []

                def poll():
                    if not sent:
                        view.sendall(b"set video.widescreen=false")
                        view.sendall(b"set video.widescreen=true")
                        sent.append(True)
                    return status

                self.renderer.poll.side_effect = poll
                reader.join(WAIT)
                self.assertEqual(self.reply, [reply])
                self.assertEqual(self.saver.call_count, 1)
                self.assertEqual(self.saver.call_args.args[0], [PRESENTER, "--set", "video.widescreen=true"])

    def test_game_dies_with_the_menu_open(self):
        settings = self.saved()
        view, _, reader = self.open(settings)
        self.renderer.wait.return_value = 9
        view.close()
        reader.join(WAIT)
        self.assertEqual(self.reply, ["The connection to the menu broke"])

    def test_last_changes_of_a_closed_window(self):
        for back in (False, True):
            with self.subTest(back=back):
                settings = self.saved(0)
                launcher, view = self.pair()
                renderer = Mock()
                renderer.wait.return_value = 0
                menu = MenuControl(launcher, renderer=renderer, settings=settings)
                view.sendall(b"open")
                view.sendall(b"set video.widescreen=true")
                view.close()  # The saved values that the launcher sent at the start are still unread.
                xbox = Mock(handle=1)
                xbox.sdl.SDL_GameControllerGetButton.side_effect = lambda _, i: back and i == 4
                self.assertFalse(menu.wait(xbox))
                self.assertEqual(self.saver.call_args.args[0], [PRESENTER, "--set", "video.widescreen=true"])

    def test_a_failed_save_is_tried_again(self):
        # A failed save, then the end of play saves it.
        settings = self.saved(1, 0)
        settings.change("video.widescreen=true")
        self.assertFalse(settings.save())
        self.assertIsNone(settings.save())  # Nothing new
        menu = MenuControl(self.pair()[0], settings=settings)
        menu.finish()
        self.assertEqual(self.saver.call_args.args[0], [PRESENTER, "--set", "video.widescreen=true"])
        self.assertIsNone(settings.save(last=True))
        # An unknown setting is dropped, and it does not stop the others.
        settings = self.saved(2, 0, 2, 0)
        settings.change("video.widescreen=true")
        settings.change("video.later=7")
        with redirect_stderr(StringIO()) as report:
            self.assertFalse(settings.save())
        self.assertIn("video.later", report.getvalue())
        self.assertEqual([call.args[0][2:] for call in self.saver.call_args_list],
                         [["video.widescreen=true", "video.later=7"], ["video.widescreen=true"], ["video.later=7"]])
        settings.change("audio.volume=50")
        self.assertTrue(settings.save())
        self.assertEqual(self.saver.call_args.args[0][2:], ["audio.volume=50"])

    def test_presenter_helper_has_no_console_window(self):
        with patch.object(front_control.oschannel, "WINDOWS", True), \
                patch.object(front_control.oschannel, "group", return_value=dict(creationflags=512)):
            self.assertEqual(front_control._quiet(), dict(creationflags=512 | 0x08000000))

    def test_the_window_gets_the_running_frame_rate(self):
        # --frame-rate is stronger than the saved value for this run, and the frame rate rows
        # change at once. So the menu shows the rate that runs, and the file keeps its value until the player changes it.
        stored = "[video]\nframe_rate = 60\nframe_rate_match_display = false\n"
        self.assertEqual(front_control.running_values(None), {})
        # With the sound helper, the window shows the sound that runs.
        self.assertEqual(front_control.running_values(None, False), {"audio.enabled": "false"})
        self.assertEqual(front_control.running_values("display", True), {"video.frame_rate_match_display": "true",
                                                                          "audio.enabled": "true"})
        self.assertEqual(front_control.running_values("display"), {"video.frame_rate_match_display": "true"})
        # Without the volume channel (a replay, --record, --frames) the game plays its own mix: 100 for each part.
        self.assertEqual(front_control.running_values(None, True, False), {
            "audio.enabled": "true", "audio.music": "100", "audio.effects": "100", "audio.speech": "100"})
        self.assertEqual(front_control.running_values(None, None, False), {})
        # N64 mode gets them as CONKER_RUNNING_VALUES, because its menu reads the file itself.
        self.assertEqual(front_control.running_text({}), "")
        self.assertEqual(front_control.running_text(front_control.running_values("display", True)),
                         "video.frame_rate_match_display=true,audio.enabled=true")
        self.assertEqual(front_control.running_values(120), {"video.frame_rate": "120",
                                                             "video.frame_rate_match_display": "false"})
        for rate, shown in ((None, ["60", "false"]), ("display", ["60", "true"]), (144, ["144", "false"])):
            settings = self.saved(stored=stored)
            launcher, view = self.pair()
            MenuControl(launcher, settings=settings, running=front_control.running_values(rate))
            self.assertEqual([view.recv(64).decode() for _ in range(2)],
                             [f"set video.frame_rate={shown[0]}", f"set video.frame_rate_match_display={shown[1]}"])
            self.assertEqual(settings.values, {"video.frame_rate": "60", "video.frame_rate_match_display": "false"})
            self.assertEqual(settings.save(), None)
        # A row that the file does not name (a presenter that failed) still shows the rate that runs.
        settings = self.saved(stored="[audio]\nvolume = 70\n")
        launcher, view = self.pair()
        MenuControl(launcher, settings=settings, running=front_control.running_values(144))
        self.assertEqual([view.recv(64).decode() for _ in range(3)],
                         ["set audio.volume=70", "set video.frame_rate=144", "set video.frame_rate_match_display=false"])
        self.assertEqual(settings.values, {"audio.volume": "70"})

    def test_a_failed_send_to_the_menu_is_reported_once(self):
        launcher, view = self.pair()
        menu = MenuControl(launcher)
        view.close()
        launcher.close()
        with redirect_stderr(StringIO()) as report:
            menu._tell("pad 0")
            menu._tell("pad 1")
        self.assertEqual(report.getvalue().count("Cannot send to the menu"), 1)

    def test_settings_without_a_presenter(self):
        with redirect_stderr(StringIO()) as report:
            settings = SavedSettings(Path("/missing/presenter"), SimpleNamespace())
            self.assertEqual((settings.values, report.getvalue()), ({}, ""))  # It is not built. Play needs no file.
            self.assertIsNone(settings.save())
            settings.change("video.widescreen=true")
            self.assertFalse(settings.save())
            self.assertIsNone(settings.save())
        self.assertIn("Cannot save the settings", report.getvalue())
        with redirect_stderr(StringIO()) as report, \
                patch("front_control.subprocess.check_output", side_effect=PermissionError("not for you")):
            self.assertEqual(SavedSettings(PRESENTER, SimpleNamespace()).values, {})
        self.assertIn("Cannot read the settings (not for you)", report.getvalue())

    def test_the_rom_path_never_reaches_the_game(self):
        # The menu inside the game process gets the saved values. The path of the player's ROM is not one of them.
        settings = self.saved(stored="[audio]\nvolume = 70\n[rom]\npath = /home/ann/Spiele/conker.z64\n")
        self.assertEqual(settings.values, {"audio.volume": "70"})

    def test_a_long_rom_path_never_reaches_the_menu(self):
        # The menu reads messages of at most 64 bytes (port/front/control.cpp). A long path must never be one of them.
        path = "/home/" + "Jörg 日本/" * 20 + "conker.z64"
        settings = self.saved(stored=f"[video]\nwidescreen = false\n[rom]\npath = {path}\n[audio]\nvolume = 70\n")
        launcher, view = self.pair()
        MenuControl(launcher, settings=settings)
        launcher.close()
        sent = []
        while message := view.recv(4096):
            sent.append(message)
        self.assertEqual(sent, [b"set video.widescreen=false", b"set audio.volume=70"])
        self.assertTrue(all(len(message) <= 64 for message in sent))

    def test_menu_of_n64_mode_cannot_change_settings(self):
        launcher, view = self.pair()
        view.sendall(b"set video.widescreen=true")
        with self.assertRaises(ValueError):
            MenuControl(launcher).wait()

    def test_menu_cannot_send_pad_bytes(self):
        launcher, view = self.pair()
        view.sendall(b"\x00\x00\x00\x80")
        with self.assertRaises(ValueError):
            MenuControl(launcher).wait()
