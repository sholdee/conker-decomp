"""Run directly under embeddable Python for the Win32 integration tests."""
import argparse
from contextlib import ExitStack, redirect_stderr
import hashlib
from io import StringIO
import os
from pathlib import Path, PureWindowsPath
import re
import runpy
import signal
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

PORT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PORT / "tools"))
import oschannel as channels


class WindowsPolicy(unittest.TestCase):
    """Exercise the Windows branches even in Linux CI."""
    def setUp(self):
        self.enterContext(patch.object(channels, "WINDOWS", True))

    def test_package_and_profile(self):
        here = PureWindowsPath(r"C:\Program Files\Sloprano64")
        local = PureWindowsPath(r"D:\User Name\Local")
        with patch.object(channels, "Path", PureWindowsPath), patch.dict(
                os.environ, LOCALAPPDATA=str(local), APPDATA=r"D:\User Name\Roaming"):
            self.assertEqual(channels.sessions(here), local / "Sloprano64/play-sessions")
            self.assertEqual(channels.program(here, "build/dev/conker"), here / "conker.exe")
            self.assertEqual(channels.program(here, "build/front/presenter"), here / "presenter.exe")
            self.assertEqual(channels.program(here, "tools/live_audio.py"), here / "live_audio.py")
            os.environ["LOCALAPPDATA"] = "relative"
            with self.assertRaisesRegex(ValueError, "LOCALAPPDATA"):
                channels.sessions(here)

    def test_xinput_only_controllers(self):
        with patch.dict(os.environ, clear=True):
            channels.prepare_environment()
            self.assertEqual({k: os.environ[k] for k in channels.XINPUT_ONLY}, channels.XINPUT_ONLY)
            self.assertEqual(channels.XINPUT_ONLY, {"SDL_DIRECTINPUT_ENABLED": "0", "SDL_JOYSTICK_WGI": "0",
                                                    "SDL_JOYSTICK_RAWINPUT": "0"})
        with patch.dict(os.environ, clear=True), patch.object(channels, "WINDOWS", False):
            channels.prepare_environment()
            self.assertFalse(set(channels.XINPUT_ONLY) & set(os.environ))

    def test_renderers_of_a_package(self):
        # Without conker-play.exe the package plays in N64 mode. With it, the launcher picks the saved choice or RT64.
        for play, default in ((Path("missing"), "software"), (Path(sys.executable), None)):
            parser = argparse.ArgumentParser()
            channels.render_options(parser, play)
            options = parser.parse_args([])
            self.assertEqual((options.renderer, options.pipe, options.rdp_words), (default, False, False))
            self.assertEqual(parser.parse_args(["--renderer", "rt64"]).renderer, "rt64")
        self.assertEqual(channels.missing_rt64("conker-play.exe"), "RT64 game missing at conker-play.exe")
        with self.assertRaisesRegex(ValueError, "presenter.exe"):
            channels.software_fallback(Path("."), "presenter.exe", "auto")
        for args in (["--pipe"], ["--rdp-words"], ["--presenter", "python"]):
            with self.subTest(args=args), redirect_stderr(StringIO()), self.assertRaises(SystemExit):
                parser.parse_args(args)

    def test_spawn_failure_restores_handle_flags(self):
        handles = [0x100000008, 12]
        with patch.object(os, "get_handle_inheritable", create=True, side_effect=[False, True]), \
                patch.object(os, "set_handle_inheritable", create=True) as change, \
                patch.object(subprocess, "STARTUPINFO", SimpleNamespace, create=True), \
                patch.object(subprocess, "CREATE_NEW_PROCESS_GROUP", 512, create=True), \
                patch.object(channels, "_launcher_job") as job:
            self.assertEqual(channels.group(True), {"creationflags": 512})
            job.assert_called_once()
            with self.assertRaises(OSError), channels.inherit(handles) as options:
                self.assertEqual(set(options), {"close_fds", "startupinfo"})
                self.assertTrue(options["close_fds"])
                self.assertEqual(options["startupinfo"].lpAttributeList, {"handle_list": handles})
                raise OSError
            self.assertEqual([c.args for c in change.call_args_list], [(handles[0], True), (handles[0], False)])

    def test_window_close_does_not_hide_failure_or_timeout(self):
        child, sender = Mock(), Mock()
        child.poll.return_value = None
        child.wait.side_effect = [subprocess.TimeoutExpired("game", 5), 1]
        self.assertTrue(channels.stop(child, sender))
        sender.sendall.assert_called_once_with(b"quit")
        child.terminate.assert_not_called()
        child.kill.assert_called_once()
        self.assertFalse(channels.successful(channels.game_status(1, True)))
        self.assertTrue(channels.successful(channels.game_status(0, True)))

    def test_ctrl_c_during_the_stop_leaves_no_game(self):
        child = Mock()
        child.poll.return_value = None
        child.wait.side_effect = [KeyboardInterrupt, 1]
        with self.assertRaises(KeyboardInterrupt):
            channels.stop(child)
        child.kill.assert_called_once()
        self.assertEqual(child.wait.call_count, 2)

    def test_ctrl_c_during_the_stop_of_a_game_that_stays(self):
        child = Mock()
        child.poll.return_value = None
        child.wait.side_effect = [KeyboardInterrupt, subprocess.TimeoutExpired("game", 5)]
        with self.assertRaises(KeyboardInterrupt):
            channels.stop(child)

    def test_stop_gives_up_after_the_kill(self):
        child = Mock()
        child.poll.return_value = None
        child.wait.side_effect = subprocess.TimeoutExpired("game", 5)
        self.assertFalse(channels.stop(child))
        child.kill.assert_called_once()
        child.poll.return_value = 2
        self.assertTrue(channels.stop(child))

    def windows_calls(self, reads):
        # FileIO owns real local descriptors. Stand in for the Windows pipe
        # calls underneath them and inspect what crosses each process boundary.
        win = SimpleNamespace(PIPE_ACCESS_DUPLEX=3, FILE_FLAG_FIRST_PIPE_INSTANCE=0x80000,
                              PIPE_TYPE_MESSAGE=4, PIPE_READMODE_MESSAGE=2,
                              GENERIC_READ=0x80000000, GENERIC_WRITE=0x40000000, OPEN_EXISTING=3,
                              CreateNamedPipe=Mock(), CreateFile=Mock(), SetNamedPipeHandleState=Mock(),
                              PeekNamedPipe=Mock(return_value=(1, 0)),
                              ReadFile=Mock(side_effect=reads),
                              WriteFile=Mock(side_effect=lambda h, data: (len(data), 0)))
        crt = SimpleNamespace(open_osfhandle=lambda h, flags: os.open(os.devnull, os.O_RDWR),
                              get_osfhandle=lambda fd: fd + 10000)
        for obj, key, value in ((channels, "win", win), (channels, "msvcrt", crt),
                                (channels, "_launcher_job", Mock()), (os, "O_BINARY", 0),
                                (os, "get_handle_inheritable", lambda h: False),
                                (os, "set_handle_inheritable", Mock()),
                                (subprocess, "STARTUPINFO", SimpleNamespace),
                                (subprocess, "CREATE_NEW_PROCESS_GROUP", 512)):
            self.enterContext(patch.object(obj, key, value, create=True))
        return win, runpy.run_path(str(PORT / "tools/play"))

    @staticmethod
    def process(status=None):
        child = Mock(returncode=status)
        child.poll.side_effect = lambda: child.returncode

        def wait(timeout=None):
            child.returncode = child.returncode or 0
            return child.returncode
        child.wait.side_effect = wait
        return child

    def test_windows_rt64_launch_and_window_close(self):
        # The ready byte, an idle window, one pad poll, an idle menu, then "Q" from the closed window.
        win, play = self.windows_calls([(b"1", 0), (b"\x01", 0), (b"Q", 0)])
        peeks = iter([(1, 0), (0, 0), (1, 0), (0, 0), (1, 0)])
        win.PeekNamedPipe.side_effect = lambda handle: next(peeks, (0, 0))
        args = SimpleNamespace(renderer="rt64", rom="rom", trace=True, fast=True, frames=None, audio=False, record=None)
        xbox = Mock(handle=None)
        xbox.controllers.return_value = {}
        xbox.sample.return_value = 0, 0, 0
        game = self.process()
        with patch.object(subprocess, "Popen", side_effect=[game]) as popen, redirect_stderr(StringIO()):
            self.assertEqual(play["launch"](args, None, None, None, None, xbox, None, None, None, render=None,
                                            recovering=False, stop_requested=None), 0)
        command, options = popen.call_args.args[0], popen.call_args.kwargs
        # No presenter here, so the launcher's defaults: interpolation on at 60 frames per second, widescreen off.
        self.assertEqual(command, [play["PLAY"], "rom", "--interpolation", "--frame-rate=60"])
        self.assertEqual(play["PLAY"].name, "conker-play.exe")
        env = options["env"]
        self.assertEqual(env["PORT_MEMMAP"], "1")  # --trace
        self.assertCountEqual(options["startupinfo"].lpAttributeList["handle_list"],
                              [int(env[k]) for k in ("PORT_LIVE_PAD_FD", "PORT_LIVE_QUIT_FD", "CONKER_READY_FD",
                                                    "CONKER_FRONT_FD")])
        # The closed window ends the game with the quit message, not with a forced stop.
        self.assertEqual(win.WriteFile.call_args_list[-1].args[1], b"quit")
        game.terminate.assert_not_called()

    def test_windows_fallback_to_n64_mode(self):
        win, play = self.windows_calls([BrokenPipeError])
        choose, errors = play["select_renderer"], StringIO()
        args = SimpleNamespace(renderer="rt64", pipe=False, rdp_words=False, rom="rom", presenter="auto")
        program = Path(sys.executable)
        with patch.dict(choose.__globals__, PLAY=Path("conker-play.exe"), NATIVE=program, PRESENTER=program), \
                redirect_stderr(errors):
            self.assertEqual(choose(args), [str(program)])
        self.assertEqual((args.renderer, errors.getvalue()), ("software",
                         "RT64 cannot start (RT64 game missing at conker-play.exe). Starting in N64 mode.\n"))
        # The game ends before the ready byte, as it does without Vulkan or conker-gpu.dll.
        with channels.socket_pair() as (ready, child), patch.object(
                subprocess, "Popen", return_value=self.process(2)), self.assertRaisesRegex(
                OSError, "closed before it was ready"):
            play["start_play"]([program, "rom"], {}, (), ready, child)

    def test_windows_launch_and_menu_quit(self):
        win, play = self.windows_calls([(b"\x01", 0), (b"quit", 0)])
        args = SimpleNamespace(renderer="software", rom="rom", trace=False, fast=True,
                               frames=50, audio=True, record=None)
        xbox = Mock(handle=None)
        xbox.controllers.return_value = {}
        children = [self.process() for _ in range(3)]
        with patch.object(subprocess, "Popen", side_effect=children) as popen, \
                patch.dict(os.environ, CONKER_MONITOR_FILE="outside"), \
                patch.object(play["threading"], "Thread"), redirect_stderr(StringIO()):
            self.assertEqual(play["launch"](args, None, None, None, None, xbox, None, None, None,
                                            render=[str(play["PRESENTER"])], recovering=False,
                                            stop_requested=None), 0)
        view, audio, game = [call.kwargs for call in popen.call_args_list]
        view["stdin"].close()
        for options in (view, audio, game):
            self.assertEqual(options["creationflags"], 512)
            self.assertTrue(options["close_fds"])
            self.assertNotIn("pass_fds", options)
            self.assertNotIn("process_group", options)
            self.assertNotIn("CONKER_MONITOR_FILE", options["env"])  # Only the native launcher sets it.
            listed = options["startupinfo"].lpAttributeList["handle_list"]
            self.assertCountEqual(listed, [int(v) for k, v in options["env"].items()
                                           if k.startswith(("PORT_LIVE_", "CONKER_FRONT_")) and k.endswith("_FD")])
        self.assertNotIn("CONKER_FRONT_FD", game["env"])
        self.assertEqual(game["env"]["PORT_ORACLE_FRAMES"], "50")
        self.assertEqual([c.args[2] for c in win.CreateNamedPipe.call_args_list], [8, 14, 8, 8, 14, 14])
        # The audio pipe holds the largest DMA message: 4 + 0x40000 bytes each way.
        self.assertEqual([c.args[4:6] for c in win.CreateNamedPipe.call_args_list],
                         [(65536,) * 2, (262148,) * 2, (65536,) * 2, (1 << 20,) * 2, (65536,) * 2, (65536,) * 2])
        self.assertEqual([c.args[1] for c in win.WriteFile.call_args_list], [b"volume 100", b"quit"])
        for child in children:
            child.terminate.assert_not_called()

    def test_seed_is_rechecked_under_read_lock(self):
        with tempfile.TemporaryDirectory() as work, patch.object(channels, "win", create=True) as win:
            path = Path(work).resolve() / "start.eep"
            path.write_bytes(bytes(2048))
            with self.assertRaisesRegex(ValueError, "start.eep"), ExitStack() as stack:
                channels.starting_image(path.parent, b"x" * 2048, [], stack, stack)
            win.CreateFile.assert_called_once_with(str(path), win.GENERIC_READ, 1, 0, win.OPEN_EXISTING, 0, 0)
            win.CloseHandle.assert_called_once_with(win.CreateFile.return_value)


@unittest.skipUnless(channels.WINDOWS, "requires Windows Python")
class WindowsIntegration(unittest.TestCase):
    def test_message_boundaries_timeout_and_eof(self):
        with channels.socket_pair(messages=True) as (a, b):
            a.setblocking(False)
            self.assertFalse(channels.readable(a, 0))
            with self.assertRaises(BlockingIOError):
                a.recv(64)
            b.settimeout(.01)
            with self.assertRaises(TimeoutError):
                b.recv(64)
            a.sendall(b"volume 7")
            a.sendall(b"resume")
            self.assertEqual(b.recv(64), b"volume 7")
            self.assertEqual(b.recv(64), b"resume")
            b.sendall(b"back")
            self.assertTrue(channels.readable(a, 1))
            self.assertEqual(a.recv(64), b"back")
            b.close()
            self.assertEqual(a.recv(64), b"")

    def test_real_child_receives_only_its_handles(self):
        program = r"""
import _winapi as win, os, sys
pad = int(sys.argv[1])
quit_pipe = int(os.environ['PORT_LIVE_QUIT_FD'])
audio = win.GetStdHandle(win.STD_INPUT_HANDLE)
assert win.ReadFile(audio, 64)[0] == b'audio'
win.WriteFile(audio, b'\x01')
assert win.ReadFile(quit_pipe, 4)[0] == b'quit'
assert win.ReadFile(pad, 4)[0] == bytes([0, 10, 13, 255])
win.WriteFile(pad, b'ok')
"""
        with ExitStack() as stack:
            parent, child = stack.enter_context(channels.socket_pair())
            pcm, game = stack.enter_context(channels.socket_pair(audio=True))
            # An inheritable but unlisted writer must not keep its pipe open.
            probe, writer = stack.enter_context(channels.socket_pair())
            os.set_handle_inheritable(channels.number(writer), True)
            handles = [channels.number(child)]
            env = os.environ.copy()
            sender = channels.quit_channel(stack, env, handles)
            with channels.inherit(handles) as options:
                peer = subprocess.Popen([sys.executable, "-c", program, str(handles[0])],
                                        env=env, stdin=pcm, **channels.group(), **options)
            self.addCleanup(channels.stop, peer)
            child.close()
            pcm.close()
            writer.close()
            probe.settimeout(2)
            self.assertEqual(probe.recv(1), b"")
            game.settimeout(5)
            game.sendall(b"audio")
            self.assertEqual(game.recv(1), b"\x01")
            parent.settimeout(5)
            parent.sendall(bytes([0, 10, 13, 255]))
            channels.stop(peer, sender)
            self.assertEqual(peer.returncode, 0)
            self.assertEqual(parent.recv(2), b"ok")
            self.assertEqual(parent.recv(1), b"")

    def test_reason_of_a_game_that_ends(self):
        # RT64 writes E and the reason to the handle and ends at once (port/rt64/session.h).
        program = """
import _winapi as win, os, sys
win.WriteFile(int(os.environ["CONKER_READY_FD"]), sys.argv[1].encode())
os._exit(2)
"""
        play = runpy.run_path(str(PORT / "tools/play"))

        def start(text, ready, child):
            return play["start_vulkan"]([sys.executable, "-c", program, text], os.environ, (), ready, child)
        with channels.socket_pair() as (ready, child), self.assertRaisesRegex(OSError, "^no Vulkan$"):
            start("Eno Vulkan", ready, child)
        with channels.socket_pair() as (ready, child):
            game = start("1Edevice lost", ready, child)
            self.addCleanup(channels.stop, game)
            window = play["PlayWindow"](game, ready)
            self.assertEqual(game.wait(timeout=20), 2)
            self.assertEqual(window.poll(), 2)
            window.listen()
            self.assertEqual(window.reason, "device lost")

    def test_job_closes_after_abrupt_parent_exit(self):
        # The grandchild holds stdout open until it dies. Bound its own life
        # as well, so a failed test cannot leave a process running.
        program = """
import os, subprocess, sys
sys.path.insert(0, sys.argv[1])
import oschannel
subprocess.Popen([sys.executable, "-c", "import time; time.sleep(15)"],
                 stdout=sys.stdout, **oschannel.group())
os._exit(0)
"""
        subprocess.run([sys.executable, "-c", program, str(PORT / "tools")],
                       stdout=subprocess.PIPE, timeout=5, check=True)

    def test_locked_seed(self):
        with tempfile.TemporaryDirectory() as work:
            path = Path(work) / "start.eep"
            seed = bytes(2048)
            path.write_bytes(seed)
            with ExitStack() as stack:
                self.assertEqual(Path(channels.starting_image(path.parent, seed, [], stack, stack)), path.resolve())
                with self.assertRaises(PermissionError):
                    path.write_bytes(b"x")
            path.write_bytes(b"x")


class PackageFolders(unittest.TestCase):
    """Where play finds its programs and keeps sessions and logs: in a checkout and in a Linux package (AppImage)."""
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.work = Path(work.name)
        self.package = self.work / "usr/lib/sloprano64"
        self.package.mkdir(parents=True)
        (self.package / "version.txt").write_text("Sloprano 64 test\n")
        self.checkout = self.work / "port/tools"
        self.checkout.mkdir(parents=True)
        self.enterContext(patch.object(channels, "WINDOWS", False))
        self.enterContext(patch.object(channels.sys, "platform", "linux"))
        self.enterContext(patch.object(channels.Path, "home", lambda: self.work / "home"))
        for name in ("XDG_DATA_HOME", "XDG_STATE_HOME", "CONKER_SESSIONS"):
            self.enterContext(patch.dict(os.environ, {name: ""}))
            del os.environ[name]

    def test_a_checkout_keeps_its_sessions_in_the_build_folder(self):
        self.assertEqual(channels.sessions(self.checkout), self.work / "port/build/play-sessions")

    def test_a_linux_package_keeps_sessions_in_the_data_folder(self):
        self.assertEqual(channels.sessions(self.package), self.work / "home/.local/share/sloprano64/play-sessions")
        os.environ["XDG_DATA_HOME"] = str(self.work / "data")
        self.assertEqual(channels.sessions(self.package), self.work / "data/sloprano64/play-sessions")
        os.environ["XDG_DATA_HOME"] = "relative"  # the XDG rule ignores a relative path
        self.assertEqual(channels.sessions(self.package), self.work / "home/.local/share/sloprano64/play-sessions")

    def test_the_sessions_folder_can_be_chosen(self):
        os.environ["CONKER_SESSIONS"] = str(self.work / "mine")
        for launcher in self.checkout, self.package:
            self.assertEqual(channels.sessions(launcher), self.work / "mine")
        with patch.object(channels, "WINDOWS", True), patch.dict(os.environ, LOCALAPPDATA=r"D:\Local"):
            self.assertEqual(channels.sessions(self.package), self.work / "mine")

    def test_linux_logs_are_in_the_state_folder(self):
        self.assertEqual(channels.logs(), self.work / "home/.local/state/sloprano64/logs")
        os.environ["XDG_STATE_HOME"] = str(self.work / "state")
        self.assertEqual(channels.logs(), self.work / "state/sloprano64/logs")

    def test_windows_logs_are_beside_the_sessions(self):
        local = PureWindowsPath(r"D:\User Name\Local")
        with patch.object(channels, "WINDOWS", True), patch.object(channels, "Path", PureWindowsPath), \
                patch.dict(os.environ, LOCALAPPDATA=str(local)):
            self.assertEqual(channels.logs(), local / "Sloprano64/logs")
            os.environ["LOCALAPPDATA"] = "relative"
            with self.assertRaisesRegex(ValueError, "LOCALAPPDATA"):
                channels.logs()

    def test_a_linux_package_has_its_programs_beside_play(self):
        for relative, name in (("build/rt64/conker-play", "conker-play"), ("build/dev/conker", "conker"),
                               ("build/front/presenter", "presenter"), ("build/rt64/conker-live", "conker-live")):
            self.assertEqual(channels.program(self.package, relative), self.package / name)
        self.assertEqual(channels.program(self.checkout, "build/rt64/conker-play"),
                         self.work / "port/build/rt64/conker-play")

    def test_a_package_gives_no_build_steps(self):
        game, play, presenter = (self.package / name for name in ("conker", "conker-play", "presenter"))
        self.assertEqual(channels.missing_game(game), f"Native game missing at {game}")
        self.assertEqual(channels.missing_rt64(play), f"RT64 game missing at {play}")
        self.assertIn("Build it with port/rt64/build.sh", channels.missing_rt64(self.checkout.parent / "build/conker-play"))
        self.assertIn("port/build/dev", channels.missing_game(self.checkout.parent / "build/dev/conker"))
        helper = self.package / "conker-live"
        self.assertEqual(channels.missing_helper(helper), f"RT64 helper missing at {helper}")
        checkout_helper = self.checkout.parent / "build/conker-live"
        self.assertIn("Build it with port/rt64/build.sh", channels.missing_helper(checkout_helper))
        # A package has no Python presenter to fall back to.
        for choice in "auto", "cpp":
            with self.assertRaisesRegex(ValueError, f"^C\\+\\+ presenter missing at {re.escape(str(presenter))}$"):
                channels.software_fallback(self.package, presenter, choice)
        self.assertEqual(channels.software_fallback(self.checkout, presenter, "auto"),
                         [sys.executable, self.checkout / "live_video.py"])

    def test_the_help_names_the_sessions_folder_of_each_layout(self):
        self.assertEqual(channels.session_help(self.checkout), "port/build/play-sessions")
        self.assertEqual(channels.session_help(self.package), "~/.local/share/sloprano64/play-sessions")


@unittest.skipUnless(sys.platform == "linux", "Linux launcher")
class LinuxIntegration(unittest.TestCase):
    def test_only_expected_signals_are_normal(self):
        self.assertTrue(channels.successful(-signal.SIGPIPE))
        self.assertFalse(channels.successful(channels.game_status(-signal.SIGTERM, False)))
        self.assertTrue(channels.successful(channels.game_status(-signal.SIGTERM, True)))
        self.assertFalse(channels.successful(channels.game_status(-signal.SIGKILL, True)))

    @unittest.skipUnless(os.getenv("CONKER_PORT_ROM"), "needs the US ROM and Clang Release")
    def test_record_and_replay(self):
        # CI has no SDL. Supply the first 320 reads of the virtual action route
        # and consume the video stream without a window.
        run = runpy.run_path(str(PORT / "tools/play"))["run"]
        game = PORT / "build/cmake-clang-release/conker"
        xbox = Mock(handle=True)
        xbox.open.return_value = "test pad"
        xbox.sdl.SDL_PollEvent.return_value = 0
        xbox.sample.side_effect = [(0x8000 if 169 <= n < 174 or 232 <= n < 237 else 0, 0, 0)
                                   for n in range(320)]
        sink = [sys.executable, "-c", "import sys\nwhile sys.stdin.buffer.read(65536): pass"]
        with tempfile.TemporaryDirectory(dir=PORT / "build") as work, patch.dict(
                run.__globals__, NATIVE=game, Xbox=lambda: xbox, presenter_command=lambda *_: sink), \
                redirect_stderr(StringIO()) as report:
            directory = Path(work) / "movie"
            args = SimpleNamespace(controllers=False, controller=None, renderer="software",
                                   rom=Path(os.environ["CONKER_PORT_ROM"]), virtual=None, fast=True,
                                   trace=False, frames=None, audio=False, record=directory, replay=None,
                                   from_session=None, stop_after_pads=320)
            self.assertEqual(run(args), 0)
            before = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in directory.iterdir()}
            args.record, args.replay, args.stop_after_pads = None, directory, None
            self.assertEqual(run(args), 0)
            self.assertIn("Replay matched all 320 samples, endpoint and final EEPROM", report.getvalue())
            self.assertEqual(before, {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in directory.iterdir()})
            print("Linux movie SHA-256", before)


if __name__ == "__main__":
    unittest.main()
