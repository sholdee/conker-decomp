"""The launcher shows why a session failed (--message-window). The whole launcher runs with the stand-in for
conker-play of test_play_record. A stand-in for SDL's window records the text, so no window opens."""
from contextlib import contextmanager, redirect_stderr
import hashlib
from io import StringIO
import os
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import tempfile
import time
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

from test_play_record import GAME, native_movie
import front_control
import live_movie
import oschannel
import route

PLAY = Path(__file__).resolve().parents[1] / "tools/play"


class Options(unittest.TestCase):
    def test_a_short_form_of_an_option_is_refused(self):
        # start.py of a package looks for the exact --rom and the exact options of automatic runs.
        for option in ("--ro", "--fas", "--recov"):
            with self.subTest(option=option):
                result = subprocess.run([sys.executable, "-B", str(PLAY), option], capture_output=True, text=True,
                                        timeout=60)
                self.assertEqual(result.returncode, 2)
                self.assertIn(f"play: error: unrecognized arguments: {option}", result.stderr)


class MessageWindow(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory(prefix="play window ")
        self.addCleanup(work.cleanup)
        self.work = Path(work.name)
        self.rom = self.work / "rom"
        self.rom.write_bytes(b"test ROM")
        self.game = self.work / "game"
        self.game.write_text(f"#!{sys.executable}\n{GAME}")
        self.game.chmod(0o700)
        self.sessions = self.work / "sessions"
        self.presenter = self.game  # of the N64 mode
        self.pause = 0
        self.ctrl_c = False  # while a window is open
        self.terminal_type = StringIO

    def controller(self):
        xbox = Mock(handle=True)
        xbox.controllers.return_value = {0: "pad"}
        xbox.sample.side_effect = (time.sleep(self.pause) or [0, 1, 2] for n in range(1000))
        xbox.sdl.SDL_PollEvent.return_value = 0  # no event. A plain Mock is true, and the launcher would poll without end.
        xbox.sdl.SDL_GameControllerGetButton.return_value = 0  # Back is not held, so the launcher opens no menu.
        return xbox

    def start(self, mode, *options, window=True):
        """Run the launcher as the desktop entry does. Return the exit status and the texts of the windows."""
        shutil.rmtree(self.sessions, ignore_errors=True)
        arguments = ["play", *(["--rom", str(self.rom)] if "--rom" not in options else []), "--renderer", "rt64", "--silent",
                     *(["--message-window"] if window else []), *map(str, options)]
        # This runs the real main part, so it must not see the folders of the person who runs the test.
        env = dict(TEST_GAME_MODE=mode, TEST_GAME_LOG=str(self.work / "log"), TEST_GAME_WINDOW="16:9", HOME=str(self.work),
                   SDL_VIDEODRIVER="offscreen",  # N64 mode takes the presenter of port/build/front if it is there
                   **{name: str(self.work / name) for name in ("XDG_DATA_HOME", "XDG_CONFIG_HOME", "APPDATA", "LOCALAPPDATA")},
                   **{name: str(self.game) for name in ("CONKER_PLAY", "CONKER_NATIVE", "CONKER_RT64")})
        self.before_window = []  # the last line on the terminal when each window opens
        self.saves = []  # the block that the game wrote, as the file has it then, and if the lock is free
        save = self.work / "XDG_DATA_HOME/sloprano64/sloprano64-us.eep"

        def show(text):
            if save.exists():
                with save.with_name(save.name + ".lock").open("ab") as lock:
                    self.saves.append((save.read_bytes()[72:80], oschannel.lock(lock)))
            self.before_window.append(terminal.getvalue().splitlines()[-1])
            if self.ctrl_c:
                raise KeyboardInterrupt

        with patch.dict(os.environ, env), patch.object(sys, "argv", arguments), \
                redirect_stderr(self.terminal_type()) as terminal, \
                patch.object(live_movie, "Xbox", self.controller), \
                patch.object(route, "US_SHA1", hashlib.sha1(b"test ROM").hexdigest()), \
                patch.object(front_control, "play_graphics", lambda presenter, args: []), \
                patch.object(oschannel, "sessions", lambda launcher: self.sessions), \
                patch.object(oschannel, "software_fallback", lambda *unused: [str(self.presenter)]), \
                patch.object(oschannel, "show_message", side_effect=show) as shown, self.assertRaises(SystemExit) as end:
            runpy.run_path(str(PLAY), run_name="__main__")
        self.terminal = terminal.getvalue()
        texts = [call.args[0] for call in shown.call_args_list]
        for text in texts:
            # Only the command for the recording needs a folder of the player.
            self.assertNotIn(str(self.work), "".join(line for line in text.splitlines() if "--recover" not in line))
        return end.exception.code, texts

    def session(self):
        (path,) = self.sessions.iterdir()
        return path

    def recover_text(self):
        return ("Your recording is not complete. To get it back, start the game again with these options:\n"
                f"--recover '{self.session()}' --out NEW_FOLDER")

    def software(self, mode, presenter):
        """Run the N64 mode. Its separate presenter ends with status 0 when the player closes the window."""
        self.presenter = self.work / "presenter"
        self.presenter.write_text(f"#!{sys.executable}\n{presenter}")
        self.presenter.chmod(0o700)
        self.pause = .01
        return self.start(mode, "--renderer", "software", "--presenter", "python")

    def test_reason_of_the_game(self):
        for mode in ("lost device in parts", "lost device"):
            status, texts = self.start(mode)
            self.assertEqual((status, self.before_window), (1, ["game exited before the movie boundary"]))
            self.assertEqual(texts, ["The game stopped: the graphics device was lost (vkQueueSubmit) in rom.\n\n" +
                                     self.recover_text()])
        # The command of the window works.
        out = self.work / "out"
        status, texts = self.start_recovery(self.session(), out)
        self.assertEqual((status, texts), (0, []))
        self.assertEqual(len(native_movie.load_session(out)["samples"]), 11)

    @contextmanager
    def fast_clock(self, stays=False):
        """Let the limits of the launcher end sooner. With stays, a killed process looks as if it still exists."""
        started, killed = [], set()
        clock, init, wait, poll, kill = (time.monotonic, *(getattr(subprocess.Popen, name) for name in (
            "__init__", "wait", "poll", "kill")))

        def short_wait(child, timeout=None):
            if child in killed:
                self.assertIsNotNone(timeout, "the launcher would wait without a limit")
                raise subprocess.TimeoutExpired("game", timeout)
            return wait(child, timeout and min(timeout, .5))

        def noted_kill(child):
            kill(child)
            if stays:
                killed.add(child)

        with patch.object(time, "monotonic", lambda: 20 * clock()), \
                patch.object(subprocess.Popen, "__init__", lambda child, *args, **options: (
                    started.append(child), init(child, *args, **options))[1]), \
                patch.object(subprocess.Popen, "wait", short_wait), patch.object(subprocess.Popen, "kill", noted_kill), \
                patch.object(subprocess.Popen, "poll", lambda child: None if child in killed else poll(child)):
            yield killed
        for child in killed:
            wait(child)
        self.assertNotIn(None, [poll(child) for child in started])

    def test_game_that_hangs_after_its_error(self):
        why = "The game stopped: the graphics device was lost (vkQueueSubmit) in rom."
        for mode in ("lost device, then hangs", "lost device, ignores the stop, then hangs", "lost device, then goes on"):
            with self.subTest(mode=mode), self.fast_clock():
                self.pause = .01
                status, texts = self.start(mode)
                self.assertEqual((status, self.before_window), (1, ["the game reported an error but did not end"]))
                self.assertEqual(texts, [f"{why}\n\n{self.recover_text()}"])
        # The last game went on after its error. The recording has all of it.
        self.assertGreater(len(native_movie.load_prefix(self.session())["samples"]), 12)
        with self.fast_clock(), patch.object(live_movie.ReconnectingPad, "word", lambda pad: 0):
            self.assertEqual(self.start_free("lost device, then hangs"), (1, [f"{why}\n\nThis session has no recording."]))

    def test_hang_after_an_error_at_the_end_of_play(self):
        with self.fast_clock():
            status, texts = self.start("error before save, then hangs, closed")
        self.assertEqual((status, self.before_window), (1, ["game timed out closing the native movie"]))
        self.assertEqual(texts, ["The game stopped: broken.\n\n" + self.recover_text()])

    def test_process_that_stays_after_the_kill(self):
        with self.fast_clock(stays=True) as killed:
            status, texts = self.start("lost device, ignores the stop, then hangs")
            self.assertEqual(len(killed), 1)
            self.assertEqual(status, 1)
            self.assertEqual(texts, [
                "The game stopped: the graphics device was lost (vkQueueSubmit) in rom.\n\n"
                "The launcher could not end the game, and a restart of the computer can be necessary.\n\n" +
                self.recover_text()])
        # The launcher closed the recording, and a new start works.
        self.assertEqual(self.start_recovery(self.session(), self.work / "out"), (0, []))
        self.assertEqual(len(native_movie.load_session(self.work / "out")["samples"]), 11)

    def test_save_is_on_disk_before_the_window(self):
        flush = os.fsync
        slow_disk = patch.object(os, "fsync", lambda file: (time.sleep(.1), flush(file)))
        for mode in ("crash", "lost device, ignores the stop, then hangs"):
            with self.subTest(mode=mode), slow_disk, self.fast_clock(stays=True):
                shutil.rmtree(self.work / "XDG_DATA_HOME", ignore_errors=True)
                status, texts = self.start(mode)
                self.assertEqual((status, len(texts), self.saves), (1, 1, [(b"progress", True)]))

    def test_process_that_stays_at_the_end_of_play(self):
        stays = "The launcher could not end the game, and a restart of the computer can be necessary."
        mode = "hang after save, ignores the stop"
        with self.fast_clock(stays=True):
            self.assertEqual(self.start(f"{mode}, closed"), (1, [f"{stays}\n\nYour recording is saved."]))
        with self.fast_clock(stays=True):
            self.assertEqual(self.software(mode, "import time; time.sleep(.3)"), (
                1, [f"The game did not end after its final save.\n\n{stays}\n\nYour recording is saved."]))

    def test_start_that_stays_after_the_kill(self):
        with self.fast_clock(stays=True), patch.object(oschannel, "software_fallback", lambda *unused: [str(self.game)]):
            status, texts = self.start("no device, ignores the stop, then hangs")
        self.assertEqual(texts[0], "RT64 cannot start: no device (vkQueueSubmit). The launcher could not end the game, and a "
                                   "restart of the computer can be necessary.\n\n"
                                   "The game starts in N64 mode after you close this message.")

    def test_hang_without_an_error_has_no_limit(self):
        launcher = runpy.run_path(str(PLAY))
        game, channel = Mock(), Mock()
        game.poll.return_value = None
        channel.recv.side_effect = BlockingIOError
        window = launcher["PlayWindow"](game, channel)
        with patch.object(time, "monotonic", side_effect=(n * 1000 for n in range(1000))):
            self.assertEqual([window.poll() for n in range(5)], [None] * 5)

    def start_recovery(self, session, out):
        kept = self.work / "kept"
        shutil.copytree(session, kept)
        return self.start("", "--recover", kept, "--out", out)

    def test_crash_without_a_reason(self):
        status, texts = self.start("crash")
        self.assertEqual((status, self.before_window), (1, ["game exited before the movie boundary"]))
        self.assertEqual(texts, ["The game stopped unexpectedly (status 9).\n\n" + self.recover_text()])

    def test_free_play(self):
        for mode, why in (("crash", "The game stopped unexpectedly (status 9)."),
                          ("lost device", "The game stopped: the graphics device was lost (vkQueueSubmit) in rom.")):
            with self.subTest(mode=mode), patch.object(live_movie.ReconnectingPad, "word", lambda pad: 0):
                status, texts = self.start_free(mode)
                self.assertEqual((status, texts), (1, [f"{why}\n\nThis session has no recording."]))

    def start_free(self, mode):
        # Free play has one request byte for each read, without a state.
        game = self.game.read_text()
        self.game.write_text(game.replace("os.write(pads, state)", 'os.write(pads, b"\\1")')
                             .replace("command = commands.read(1)", 'command = bytes(1) if read == 100 else b"\\1"'))
        try:
            return self.start(mode, "--no-record")
        finally:
            self.game.write_text(game)

    def test_normal_end_shows_nothing(self):
        self.assertEqual(self.start("closed"), (0, []))
        self.assertTrue((self.session() / "native-movie.json").is_file())

    def test_error_after_the_player_closed_the_window(self):
        # The recording is saved, so the player loses nothing.
        status, texts = self.start("error after save, closed")
        self.assertEqual((status, texts), (1, []))
        self.assertIn("exited with status 2", self.terminal)
        self.assertTrue((self.session() / "native-movie.json").is_file())
        # Here it is not.
        status, texts = self.start("error before save, closed")
        self.assertEqual(texts, ["The game stopped: broken.\n\n" + self.recover_text()])

    def test_failed_start_continues_in_n64_mode(self):
        for mode, why in (("no device", "no device (vkQueueSubmit)"), ("no device in parts", "no device (vkQueueSubmit)"),
                          ("no Vulkan", "the Vulkan presenter closed before it was ready")):
            with self.subTest(mode=mode):
                status, texts = self.start(mode)
                self.assertEqual(texts[0], f"RT64 cannot start: {why}.\n\nThe game starts in N64 mode after you close "
                                           "this message.")
                self.assertIn(f"RT64 cannot start ({why}). RT64 needs a graphics card", self.terminal)
                if mode.startswith("no device"):  # The N64 mode of this stand-in ends with a crash.
                    self.assertEqual(texts[1:], ["The game stopped unexpectedly (status 9).\n\n" + self.recover_text()])

    def test_own_errors_of_the_launcher(self):
        status, texts = self.start("", "--rom", self.work / "no rom")
        self.assertEqual(status, 1)
        self.assertIn(str(self.work / "no rom"), self.before_window[0])
        self.assertEqual(texts, ["No such file or directory: no rom."])
        other = self.work / "other.z64"
        other.write_bytes(b"other")
        self.assertEqual(self.start("", "--rom", other)[1], ["Expected the retail US big-endian ROM."])

        self.assertEqual(self.wrong_settings(ValueError("wrong settings")), (1, ["Wrong settings."]))
        self.assertEqual(self.before_window, ["wrong settings"])

    def wrong_settings(self, error):
        """Fail before run()."""
        with patch.object(oschannel, "program", lambda here, name: self.game), \
                patch.object(front_control, "preferences", side_effect=error):
            return self.start("", "--renderer", "software")

    def test_closed_before_the_first_read(self):
        for start in (self.start, lambda mode: self.software(mode, "")):
            self.assertEqual(start("closed at once"), (1, []))
            self.assertEqual(self.terminal.splitlines()[-1], "movie closed before the first game input")

    def test_error_at_the_end_of_a_saved_recording(self):
        status, texts = self.software("error after save", "import time; time.sleep(.3)")
        self.assertEqual((status, self.before_window), (1, ["game exited with status 2 at movie close"]))
        self.assertEqual(texts, ["The game stopped unexpectedly (status 2).\n\nYour recording is saved."])
        self.assertTrue((self.session() / "native-movie.json").is_file())

    def test_unexpected_error(self):
        text = "The launcher stopped because of an unexpected error (KeyError)."
        with patch.object(native_movie.RecordJournal, "boundary", side_effect=KeyError("x")):
            status, texts = self.start("closed")
        self.assertEqual((status, texts), (1, [f"{text}\n\nThis session has no recording."]))
        self.assertIn("Traceback", self.terminal)
        self.assertEqual(self.before_window, ["KeyError: 'x'"])
        self.assertEqual(self.wrong_settings(KeyError("y")), (1, [text]))
        self.assertIn("KeyError: 'y'", self.terminal)

    def test_terminal_is_gone(self):
        class Gone(StringIO):
            def write(self, text):
                if any(part in text for part in ("Incomplete native movie", "game exited before")):
                    raise BrokenPipeError(32, "Broken pipe")
                return super().write(text)

        self.terminal_type = Gone
        status, texts = self.start("crash")
        self.assertEqual((status, texts), (1, ["The game stopped unexpectedly (status 9).\n\n" + self.recover_text()]))

    def test_ctrl_c_closes_the_window(self):
        self.ctrl_c = True
        self.assertEqual(self.start("crash")[0], 1)
        self.assertEqual(self.start("", "--rom", self.work / "none")[0], 1)

    def test_recover_line_has_the_whole_folder(self):
        here = os.getcwd()
        self.addCleanup(os.chdir, here)
        os.chdir(self.work)
        texts = self.start("crash", "--record", "my session")[1]
        self.assertIn(f"--recover '{self.work.resolve()}/my session' --out NEW_FOLDER", texts[0])

    def test_text_for_the_window(self):
        plain = runpy.run_path(str(PLAY))["plain"]
        args = SimpleNamespace(rom=Path("/games/rom"), out=Path("/games"), record=Path("/home/ann/rec"))
        for home, text, expected in (
                ("/home/ann", "cannot read /home/ann/x", "cannot read ~/x"), ("/home/ann/", "in '/home/ann'.", "in '~'."),
                ("/home/ann", "in /home/ann.", "in ~."), ("/home/ann", "/home/anna/x", "/home/anna/x"),
                ("/home/ann", "/home/ann.old/x", "/home/ann.old/x"), ("/home/ann", "/mnt/home/ann/x", "/mnt/home/ann/x"),
                ("/", "cannot read '/'", "cannot read '/'"), ("/home/ann", "no /games/rom: wrong", "no rom: wrong"),
                ("/home/ann", "no /games/rom2", "no games/rom2"),
                ("/home/ann", "copy /home/ann/rec/final.eep", "copy ~/rec/final.eep"),
                ("/home/ann", "Cannot use the save /home/ann/s.eep: another game uses it. Choose another file with --save FILE, "
                 "or use --no-save --no-record to start with a blank save and keep nothing.",
                 "Cannot use the save ~/s.eep: another game uses it."),
                ("/home/ann", "Cannot use the save /s.eep: another game uses it. Close the other game, choose another file with "
                 "--save FILE, or use --no-save.", "Cannot use the save /s.eep: another game uses it. Close the other game"),
                ("/home/ann", "Set APPDATA to an absolute path, or choose a save with --save FILE",
                 "Set APPDATA to an absolute path")):
            with self.subTest(text=text), patch.dict(os.environ, HOME=home):
                self.assertEqual(plain(args, ValueError(text)), expected)

    def test_home_folder_that_is_a_link(self):
        plain = runpy.run_path(str(PLAY))["plain"]
        real, home = self.work.resolve() / "var/home", self.work / "home"
        (real / "ann").mkdir(parents=True)
        home.symlink_to(real)
        with patch.dict(os.environ, HOME=str(home / "ann")):
            for folder in (home, real):
                self.assertEqual(plain(SimpleNamespace(), ValueError(f"copy {folder}/ann/a to {folder}/anna/b")),
                                 f"copy ~/a to {folder}/anna/b")

    def test_an_error_after_the_session_is_shown_too(self):
        """The player's save is written after the game, also after the player closed the window."""
        play = runpy.run_path(str(PLAY))
        Ending, report = play["Ending"], play["report"]
        args = Mock(message_window=True, **dict.fromkeys(("controllers", "fast", "frames", "recover", "replay",
                                                          "stop_after_pads", "virtual")))
        for closed in (False, True):
            args.ending = Ending()
            args.ending.closed, args.ending.recording = closed, "Your recording is saved."
            with patch.object(oschannel, "show_message") as shown:
                report(args, ValueError("The last save is lost"))
            shown.assert_called_once_with("The last save is lost.\n\nYour recording is saved.")
        args.ending.why, args.ending.closed = "The game stopped: broken", False
        with patch.object(oschannel, "show_message") as shown:
            report(args, ValueError("The last save is lost"))
        shown.assert_called_once_with("The game stopped: broken.\n\nThe last save is lost.\n\nYour recording is saved.")

    def test_no_window_without_the_option_or_in_automatic_runs(self):
        self.assertEqual(self.start("crash", window=False)[1], [])
        session = self.session().rename(self.work / "partial")
        # Each of these fails, so it would show a window.
        for options in (("--stop-after-pads", 30), ("--fast",), ("--frames", 5), ("--virtual", "detach"), ("--replay", session),
                        ("--recover", self.work / "none", "--out", self.work / "x"), ("--rom", self.work / "none", "--frames", 5)):
            with self.subTest(options=options):
                status, texts = self.start("crash", *options)
                self.assertNotEqual(status, 0)
                self.assertEqual(texts, [])
        with patch.object(self, "controller", side_effect=ValueError("no SDL")):
            self.assertEqual(self.start("", "--controllers"), (1, []))

    def test_sdl_call(self):
        show = Mock(return_value=0)
        with patch.object(oschannel.ctypes, "CDLL", return_value=Mock(SDL_ShowSimpleMessageBox=show)):
            self.assertTrue(oschannel.show_message("Größe"))
            show.assert_called_once_with(0x20, b"Sloprano 64", "Größe".encode(), None)
            show.return_value = -1  # for example no desktop
            self.assertFalse(oschannel.show_message("text"))
        with patch.object(oschannel.ctypes, "CDLL", side_effect=OSError("no SDL")):
            self.assertFalse(oschannel.show_message("text"))


if __name__ == "__main__":
    unittest.main()
