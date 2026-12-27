"""Check the live SDL route with signed, asymmetric stereo samples.

Windows Python runs this file directly for the Wine test liveaudio_helper (port/CMakeLists.txt)."""
from contextlib import ExitStack, redirect_stderr
import ctypes
from io import StringIO
import os
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import Mock, patch

PLAYER = Path(__file__).resolve().parents[1] / "tools/live_audio.py"
sys.path.insert(0, str(PLAYER.parent))
import live_audio  # noqa: E402
from live_audio import Player, StarvedSound, adjust_volume  # noqa: E402
import oschannel  # noqa: E402

RATE = 22018
PACKET = 736 * 4  # one full AI buffer: 736 stereo frames, about 33.4 ms at RATE


def setUpModule():
    os.environ.pop("CONKER_AUDIO_MUTED", None)  # a muted helper opens no device, and some cases then wait forever


class LiveAudioTest(unittest.TestCase):
    def test_volume(self):
        samples = struct.pack(">4h", -32768, 32767, -7, 7)
        self.assertEqual(adjust_volume(samples, 100), samples)
        self.assertEqual(adjust_volume(samples, 0), bytes(len(samples)))
        self.assertEqual(adjust_volume(samples, 50), struct.pack(">4h", -16384, 16383, -3, 3))

    def test_guest_stereo_reaches_disk(self):
        self.play_to_disk(100)

    def test_menu_volume_reaches_disk(self):
        self.play_to_disk(50)

    def test_mute_reaches_disk_at_once(self):
        # Sound off is a mute in the helper. The game's packets still come, but no device opens, so the
        # disk driver (in place of the speakers) gets nothing. An unmute opens a device at the next packet, and a
        # mute closes it before the next packet.
        try:
            ctypes.CDLL("libSDL2-2.0.so.0")
        except OSError as exc:
            self.skipTest(f"Host SDL integration requires SDL2 ({exc})")
        quiet, heard, after = ((n, -n, 3 * n, -3 * n) * 128 for n in (101, 202, 303))
        with tempfile.TemporaryDirectory() as tmp:
            output = Path(tmp) / "device.raw"
            parent, child = socket.socketpair(type=socket.SOCK_SEQPACKET)
            launcher, control = socket.socketpair(type=socket.SOCK_SEQPACKET)
            env = dict(os.environ, SDL_AUDIODRIVER="disk", SDL_DISKAUDIOFILE=str(output), CONKER_AUDIO_MUTED="1",
                       CONKER_FRONT_FD=str(control.fileno()))
            with parent, child, launcher, control, subprocess.Popen(
                [sys.executable, PLAYER], stdin=child, stderr=subprocess.PIPE, env=env, pass_fds=(control.fileno(),),
            ) as player:
                try:
                    self.mute_steps(player, parent, launcher, output, quiet, heard, after)
                finally:
                    if player.poll() is None:
                        player.kill()

    def mute_steps(self, player, parent, launcher, output, quiet, heard, after):
        """The steps of test_mute_reaches_disk_at_once, which stops the helper if one fails."""
        def send(samples):
            parent.sendall(struct.pack("<I", 44100) + struct.pack(">512h", *samples))
            time.sleep(.3)

        def written(samples):
            # The device can write either byte order: SDL2 of Ubuntu wrote big-endian samples.
            data = output.read_bytes() if output.exists() else b""
            return any(struct.pack(f"{order}512h", *samples) in data for order in "<>")

        send(quiet)
        self.assertFalse(output.exists() and output.stat().st_size, "a muted helper opened a device")
        launcher.sendall(b"unmute")
        time.sleep(.3)
        send(heard)
        deadline = time.monotonic() + 3
        while not written(heard) and time.monotonic() < deadline:
            time.sleep(.02)
        launcher.sendall(b"mute")
        time.sleep(.3)
        send(after)
        parent.shutdown(socket.SHUT_WR)
        _, log = player.communicate(timeout=2)
        self.assertEqual(player.returncode, 0, log)
        self.assertEqual(log.count(b"44100 Hz"), 1, log)
        self.assertTrue(written(heard), log)
        self.assertFalse(written(quiet) or written(after), log)
        self.assertIn(b"packets=3 ", log)

    def play_to_disk(self, volume):
        try:
            ctypes.CDLL("libSDL2-2.0.so.0")
        except OSError as exc:
            self.skipTest(f"Host SDL integration requires SDL2 ({exc})")
        samples = (1234, -5678, -32768, 32767) * 128
        with tempfile.TemporaryDirectory() as tmp:
            output = Path(tmp) / "device.raw"
            parent, child = socket.socketpair(type=socket.SOCK_SEQPACKET)
            launcher, control = socket.socketpair(type=socket.SOCK_SEQPACKET)
            env = dict(os.environ, SDL_AUDIODRIVER="disk", SDL_DISKAUDIOFILE=str(output))
            fds = ()
            if volume != 100:
                env["CONKER_FRONT_FD"] = str(control.fileno())
                fds = (control.fileno(),)
                launcher.sendall(f"volume {volume}".encode())
            with parent, child, launcher, control, subprocess.Popen(
                [sys.executable, PLAYER], stdin=child, stderr=subprocess.PIPE,
                env=env, pass_fds=fds,
            ) as player:
                parent.sendall(struct.pack("<I", 44100) + struct.pack(">512h", *samples))
                expected = struct.pack("<512h", *(int(sample * volume / 100) for sample in samples))
                deadline = time.monotonic() + 3
                while player.poll() is None and time.monotonic() < deadline:
                    if output.exists() and expected in output.read_bytes():
                        break
                    time.sleep(.02)
                parent.shutdown(socket.SHUT_WR)
                _, log = player.communicate(timeout=2)
                self.assertEqual(player.returncode, 0, log)
                self.assertIn(b"44100 Hz", log)
                self.assertTrue(expected in output.read_bytes(), log)


class StarvedSoundTest(unittest.TestCase):
    def test_estimate_counts_only_silence_of_5_ms_or_more(self):
        starved = StarvedSound()
        packet_s = PACKET / (RATE * 4)
        starved.arrive(10.0, 0, RATE)  # the first packet after the device opens: nothing before it
        starved.left(PACKET)
        t = 10.0 + packet_s + .003  # the queue ran dry 3 ms ago: below the limit
        starved.arrive(t, 0, RATE)
        starved.left(PACKET)
        self.assertEqual((starved.count, starved.ms), (0, 0))
        t += packet_s + .100  # 100 ms after the queued sound ran out
        starved.arrive(t, 0, RATE)
        starved.left(PACKET)
        self.assertEqual((starved.count, starved.ms), (1, 100))
        t += .010  # sound still waits in the queue: not starved, however late
        starved.arrive(t + 1, PACKET, RATE)
        starved.left(2 * PACKET)
        self.assertEqual(starved.count, 1)

    def test_a_dropped_packet_leaves_only_the_queued_sound(self):
        starved = StarvedSound()
        starved.arrive(0.0, 0, RATE)
        starved.left(PACKET)  # queued
        starved.arrive(0.001, PACKET, RATE)
        starved.left(PACKET)  # this packet was dropped: the queue still holds only the first
        starved.arrive(0.001 + PACKET / (RATE * 4) + .050, 0, RATE)
        self.assertEqual((starved.count, starved.ms), (1, 50))

    def test_restart_forgets_the_gap_before_the_device_opens(self):
        starved = StarvedSound()
        starved.arrive(0.0, 0, RATE)
        starved.left(PACKET)
        starved.restart()
        starved.arrive(5.0, 0, RATE)
        self.assertEqual(starved.count, 0)


class PlayerTest(unittest.TestCase):
    def player(self, queued):
        sdl = Mock()
        sdl.SDL_OpenAudioDevice.return_value = 1
        sdl.SDL_QueueAudio.return_value = 0
        sdl.SDL_GetQueuedAudioSize.side_effect = queued
        replies = []
        return Player(sdl, lambda byte: replies.append(byte) or True), replies

    def test_each_reply_is_one_byte(self):
        # The game reads the reply into one byte. A longer message would fail its ReadFile (ERROR_MORE_DATA) on
        # Windows and drop that buffer. Above 50 ms the helper asks for short DMAs; below 16.7 ms it stops.
        fifty, sixtieth = RATE * 4 // 20, RATE * 4 // 60
        player, replies = self.player([0, fifty + 4, fifty + 4, sixtieth + 4, sixtieth, 0])
        with redirect_stderr(StringIO()):
            for _ in range(6):
                player.packet(struct.pack("<I", RATE) + bytes(PACKET))
        self.assertEqual(replies, [b"\x01", b"\x00"])

    def test_a_reply_that_must_wait_is_sent_at_the_next_buffer(self):
        sdl = Mock()
        sdl.SDL_OpenAudioDevice.return_value = 1
        sdl.SDL_QueueAudio.return_value = 0
        sdl.SDL_GetQueuedAudioSize.return_value = RATE
        answers = [False, True]
        sent = []
        player = Player(sdl, lambda byte: sent.append(byte) or answers.pop(0))
        with redirect_stderr(StringIO()):
            player.packet(struct.pack("<I", RATE) + bytes(PACKET))
            self.assertFalse(player.device_ahead)
            player.packet(struct.pack("<I", RATE) + bytes(PACKET))
        self.assertTrue(player.device_ahead)
        self.assertEqual(sent, [b"\x01", b"\x01"])

    def play_with(self, queued, unread=False, fault=False):
        """live_audio.play on a Linux socket with a scripted device: queued(game) gives the bytes at the device for each
        packet. unread: the game ends before the helper reads, with an answer that it did not read. Returns the count
        of the packets that reached the device."""
        game, helper = socket.socketpair(type=socket.SOCK_SEQPACKET)
        sdl = Mock()
        sdl.SDL_OpenAudioDevice.return_value = 1
        sdl.SDL_QueueAudio.return_value = -1 if fault else 0
        sdl.SDL_GetError.return_value = b"scripted failure"
        sdl.SDL_GetQueuedAudioSize.side_effect = lambda device: queued(game)
        with game, helper, patch.object(live_audio, "LazySDL", lambda: sdl), redirect_stderr(StringIO()):
            for _ in range(3):
                game.sendall(struct.pack("<I", RATE) + bytes(4))
            if unread:
                helper.send(b"\x01")
                game.close()
            live_audio.play(helper)
        return sdl.SDL_QueueAudio.call_count

    # The game ended with an answer that it did not read. Linux then reports ECONNRESET once: at the next read, before
    # the packets that wait, or at the next answer. audio_reset.cpp has the same three cases for the native helper.
    @unittest.skipIf(oschannel.WINDOWS, "a Linux socket")
    def test_a_reset_at_the_read_is_the_end_of_the_game(self):
        self.assertEqual(self.play_with(lambda game: 0, unread=True), 3)

    @unittest.skipIf(oschannel.WINDOWS, "a Linux socket")
    def test_a_reset_at_the_answer_is_the_end_of_the_game(self):
        steps = [0, RATE * 4 // 20 + 4, 0]  # the second packet gets the answer 1, the third one the answer 0

        def queued(game):
            if len(steps) == 1:
                game.close()
            return steps.pop(0)

        self.assertEqual(self.play_with(queued), 2)

    @unittest.skipIf(oschannel.WINDOWS, "a Linux socket")
    def test_a_fault_of_the_device_after_a_reset_is_an_error(self):
        with self.assertRaisesRegex(OSError, "scripted failure"):
            self.play_with(lambda game: 0, unread=True, fault=True)

    def test_mute(self):
        # A muted helper counts the game's packets, opens no device and queues nothing. It is never
        # ahead, so it ends a request for short DMAs. A mute closes an open device; an unmute opens one at the next
        # packet.
        sdl = Mock()
        sdl.SDL_OpenAudioDevice.return_value = 1
        sdl.SDL_QueueAudio.return_value = 0
        sdl.SDL_GetQueuedAudioSize.return_value = RATE
        sent = []
        player = Player(sdl, lambda byte: sent.append(byte) or True, muted=True)
        packet = struct.pack("<I", RATE) + bytes(PACKET)
        with redirect_stderr(StringIO()) as log:
            player.packet(packet)
            sdl.SDL_OpenAudioDevice.assert_not_called()
            player.command(b"unmute")
            player.packet(packet)
            self.assertEqual(sent, [b"\x01"])
            player.command(b"mute")
            sdl.SDL_CloseAudioDevice.assert_called_once_with(1)
            player.packet(packet)
            player.packet(struct.pack("<I", RATE) + bytes(552 * 4))
            self.assertEqual(sent, [b"\x01", b"\x00"])
            player.command(b"unmute")
            player.packet(packet)
            player.close()
        self.assertEqual(sdl.SDL_OpenAudioDevice.call_count, 2)
        # The two packets of the open device find 1 s queued, so they are dropped. The muted ones are not.
        self.assertIn("packets=5 short=1 dropped=2 ", log.getvalue())


def stats(log):
    """The counts of the helper's closing line."""
    line = next(line for line in log.splitlines() if line.startswith("Native audio: packets="))
    return dict(field.split("=") for field in line.split(": ", 1)[1].split())


def require_sdl():
    try:
        ctypes.CDLL(oschannel.SDL2)
    except OSError as exc:
        raise unittest.SkipTest(f"Host SDL integration requires SDL2 ({exc})")


@unittest.skipIf(oschannel.WINDOWS, "Linux sockets")
class PipeThreadsTest(unittest.TestCase):
    """The Windows loop (one thread for each channel) over Linux SEQPACKET sockets with SDL's dummy driver."""

    def start(self, loop="play_pipes"):
        require_sdl()
        game, pcm = socket.socketpair(type=socket.SOCK_SEQPACKET)
        launcher, menu = socket.socketpair(type=socket.SOCK_SEQPACKET)
        for end in (game, pcm, launcher, menu):
            self.addCleanup(end.close)
        program = ("import os, socket, sys; sys.path.insert(0, sys.argv[1]); import live_audio; "
                   "getattr(live_audio, sys.argv[3])(socket.socket(fileno=0), socket.socket(fileno=int(sys.argv[2])))")
        helper = subprocess.Popen([sys.executable, "-c", program, str(PLAYER.parent), str(menu.fileno()), loop],
                                  stdin=pcm, stderr=subprocess.PIPE, text=True, pass_fds=(menu.fileno(),),
                                  env=dict(os.environ, SDL_AUDIODRIVER="dummy"))
        self.addCleanup(helper.kill)
        pcm.close()
        menu.close()
        return game, launcher, helper

    def send(self, game, rate, size, count, pace=0):
        for _ in range(count):
            game.sendall(struct.pack("<I", rate) + bytes(size))
            time.sleep(pace)

    def finish(self, helper, status=0):
        _, log = helper.communicate(timeout=5)
        self.assertEqual(helper.returncode, status, log)
        return log

    def test_packet_edges_and_exit_with_the_menu_open(self):
        game, launcher, helper = self.start()
        launcher.sendall(b"volume 50")
        self.send(game, RATE, PACKET, 3, .033)
        self.send(game, RATE, 552 * 4, 2, .025)
        self.send(game, 32000, PACKET, 2, .023)
        game.shutdown(socket.SHUT_WR)  # the menu channel stays open and idle
        log = self.finish(helper)
        self.assertIn(f"{RATE} Hz", log)
        self.assertIn("32000 Hz", log)
        # Drops depend on the machine's timing, the message edges do not.
        self.assertEqual({k: stats(log)[k] for k in ("packets", "short")}, {"packets": "7", "short": "2"}, log)

    def test_drop_while_paused_then_resume_at_menu_eof(self):
        game, launcher, helper = self.start()
        self.send(game, RATE, PACKET, 1)
        self.assertIn(f"{RATE} Hz", helper.stderr.readline())  # the helper has started
        launcher.sendall(b"drop")
        time.sleep(1)  # the helper sends no acknowledgement
        self.send(game, RATE, PACKET, 3)  # discarded
        time.sleep(1)  # the menu EOF must come after them
        launcher.close()  # EOF resumes
        time.sleep(1)
        self.send(game, RATE, PACKET, 2, .033)
        game.shutdown(socket.SHUT_WR)
        log = self.finish(helper)
        self.assertEqual(stats(log)["packets"], "3", log)

    def test_exit_at_game_eof_while_paused(self):
        game, launcher, helper = self.start()
        launcher.sendall(b"keep")
        self.send(game, RATE, PACKET, 2)
        game.shutdown(socket.SHUT_WR)
        self.finish(helper)

    def test_bad_command_ends_the_helper_while_the_game_is_idle(self):
        game, launcher, helper = self.start()
        launcher.sendall(b"volume 101")
        self.assertIn("Volume outside 0 to 100", self.finish(helper, 1))

    def test_a_closed_game_at_the_reply_ends_the_stream(self):
        for loop in ("play", "play_pipes"):
            with self.subTest(loop=loop):
                game, launcher, helper = self.start(loop)
                # The third buffer finds more than 50 ms queued, and its reply meets the closed game.
                self.send(game, RATE, PACKET, 3)
                game.close()
                log = self.finish(helper)
                self.assertEqual(stats(log)["packets"], "3", log)
                self.assertNotIn("disabled", log)


def stop(process):
    process.kill()
    process.wait(5)
    for stream in (process.stdin, process.stdout, process.stderr):
        if stream:
            stream.close()


@unittest.skipUnless(oschannel.WINDOWS, "Windows pipes")
class WindowsHelper(unittest.TestCase):
    """The helper as tools/play starts it on Windows, fed by host_liveAudio (tests/live_audio_sender.c).

    CONKER_TEST_AUDIO_SENDER names live_audio_sender.exe and CONKER_TEST_SDL2 names SDL2.dll."""

    def setUp(self):
        sender, sdl = os.environ.get("CONKER_TEST_AUDIO_SENDER"), os.environ.get("CONKER_TEST_SDL2")
        if not (sender and sdl and Path(sender).is_file() and Path(sdl).is_file()):
            self.fail("set CONKER_TEST_AUDIO_SENDER and CONKER_TEST_SDL2 to existing files")
        # The ZIP layout: the helper, oschannel.py and SDL2.dll in one folder.
        work = Path(self.enterContext(tempfile.TemporaryDirectory()))
        for source in (PLAYER, PLAYER.with_name("oschannel.py"), Path(sdl)):
            shutil.copy(source, work)
        stack = self.enterContext(ExitStack())
        pcm, sending = stack.enter_context(oschannel.socket_pair(audio=True))
        self.launcher, menu = stack.enter_context(oschannel.socket_pair(messages=True))
        env = dict(os.environ, SDL_AUDIODRIVER="dummy")
        handle = oschannel.number(menu)
        with oschannel.inherit([handle]) as options:
            self.helper = subprocess.Popen([sys.executable, work / "live_audio.py"], stdin=pcm,
                                           stderr=subprocess.PIPE, text=True,
                                           env=dict(env, CONKER_FRONT_FD=str(handle)), **oschannel.group(), **options)
        self.addCleanup(stop, self.helper)  # before the folder goes
        handle = oschannel.number(sending)
        with oschannel.inherit([handle]) as options:
            self.game = subprocess.Popen([sender], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
                                         env=dict(env, PORT_LIVE_AUDIO_FD=str(handle)), **options)
        self.addCleanup(stop, self.game)
        pcm.close()
        menu.close()
        sending.close()

    def send(self, rate, size, count, pace=0):
        self.game.stdin.write(f"send {rate} {size} {count} {pace}\n")
        self.game.stdin.flush()
        answer = self.game.stdout.readline().split()
        self.assertEqual(answer[:2], ["sent", str(count)], answer)
        return int(answer[3])

    def wait_for(self, text):
        """Read the helper's log up to a line with text. A reply to a closed game ends the stream, so the game must
        not close before the helper has taken every packet."""
        lines = []
        while not lines or text not in lines[-1]:
            lines.append(self.helper.stderr.readline())
            self.assertTrue(lines[-1], lines)
        return "".join(lines)

    def finish(self, status=0, log=""):
        self.game.stdin.close()
        self.assertEqual(self.game.wait(5), 0)
        _, rest = self.helper.communicate(timeout=5)
        log += rest
        self.assertEqual(self.helper.returncode, status, log)
        return log

    def test_packet_edges_and_exit_with_the_menu_open(self):
        self.launcher.sendall(b"volume 50")
        self.send(RATE, PACKET, 3, 33)
        self.send(RATE, 552 * 4, 2, 25)
        self.send(32000, PACKET, 2, 23)
        log = self.wait_for("32000 Hz")
        time.sleep(.5)  # the helper takes the last packet
        log = self.finish(log=log)  # the menu pipe stays open and idle
        self.assertIn(f"{RATE} Hz", log)
        self.assertIn("32000 Hz", log)
        # Drops depend on the machine's timing, the message edges do not.
        self.assertEqual({k: stats(log)[k] for k in ("packets", "short")}, {"packets": "7", "short": "2"}, log)

    def test_one_byte_ahead_reply(self):
        # A burst fills SDL's queue past 50 ms. Only a one-byte reply lets the next send read it and go out.
        self.send(RATE, PACKET, 40)
        self.assertIn(f"{RATE} Hz", self.helper.stderr.readline())
        time.sleep(.2)  # the helper takes the burst and replies. No packet follows to end the state.
        self.assertEqual(self.send(RATE, PACKET, 1), 1)
        self.assertEqual(stats(self.finish())["packets"], "41")

    def test_game_exit_after_a_burst(self):
        # The helper's reply can meet the closed game. That ends the stream normally.
        self.send(RATE, PACKET, 40)
        self.finish()

    def test_largest_dma_reaches_the_helper(self):
        # The helper reads while the game writes, so the message can pass without filling the pipe. The size of the
        # pipe itself is checked in test_oschannel.py (test_windows_launch_and_menu_quit).
        self.send(RATE, 0x40000, 1)
        log = self.wait_for(f"{RATE} Hz")  # the helper has read it: the pipe is empty again
        self.send(RATE, PACKET, 1, 33)
        time.sleep(.5)
        log = self.finish(log=log)
        self.assertEqual({k: stats(log)[k] for k in ("packets", "dropped")}, {"packets": "2", "dropped": "1"})

    def test_drop_while_paused_then_resume_at_menu_eof(self):
        self.send(RATE, PACKET, 1)
        self.assertIn(f"{RATE} Hz", self.helper.stderr.readline())  # the helper has started
        self.launcher.sendall(b"drop")
        time.sleep(1)  # the helper sends no acknowledgement
        self.send(RATE, PACKET, 3)  # discarded
        time.sleep(1)  # the menu EOF must come after them
        self.launcher.close()  # EOF resumes
        time.sleep(1)
        self.send(RATE, PACKET, 2, 33)
        log = self.finish()
        self.assertEqual(stats(log)["packets"], "3", log)

    def test_bad_command_ends_the_helper_while_the_game_is_idle(self):
        self.launcher.sendall(b"volume 101")
        _, log = self.helper.communicate(timeout=5)
        self.assertEqual(self.helper.returncode, 1, log)
        self.assertIn("Volume outside 0 to 100", log)


if __name__ == "__main__":
    unittest.main()
