"""The sound helper as tools/play starts it, Python's live_audio.py and the native audio_helper side by side: the same
cases on both, through the launcher's own channels (tools/oschannel.py: SEQPACKET sockets on Linux, message pipes on
Windows) and SDL's dummy or disk driver. No sound reaches a speaker.

    python3 helper_test.py NATIVE_HELPER [unittest arguments]

For each case the two helpers must give the same exit status and the same counts. The disk cases also check that the
same samples reach SDL's output file: the stream has no zero frames, so the silence that the disk driver writes between
packets is the only timing-dependent part, and it is removed before the compare. They wait for what the helper and the
device did, not for fixed times (Helper.settled, command and play), so a loaded machine only makes them slower. On Windows, CONKER_TEST_SDL2 names SDL2.dll for Python's helper (it loads it from its own folder)."""
from contextlib import ExitStack
import os
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import unittest

PORT = Path(__file__).resolve().parents[3]
PLAYER = PORT / "tools/live_audio.py"
sys.path.insert(0, str(PLAYER.parent))
import oschannel  # noqa: E402

if oschannel.WINDOWS:
    import ctypes
    KERNEL = ctypes.WinDLL("kernel32", use_last_error=True)
    KERNEL.FlushFileBuffers.argtypes = [ctypes.c_void_p]
else:
    import fcntl
    import termios

LIMIT = 60  # seconds for a wait that a loaded machine can stretch
DEVICE = 512 * 4  # the bytes of one device buffer: the disk driver writes one at a time (AudioSpec's samples)
SILENT = bytes(4)  # one zero frame: no compare sees it
RATE = 22018
MARKER = bytes(552 * 4)  # a short AI buffer: the helper counts these on their own too, so a test can leave them out
PACKET = 736 * 4  # one full AI buffer: 736 stereo frames, about 33.4 ms at RATE
NATIVE = None  # set by main


def stats(log):
    """The counts of the helper's closing line."""
    line = next(line for line in log.splitlines() if line.startswith("Native audio: packets="))
    return dict(field.split("=") for field in line.split(": ", 1)[1].split())


def frames(seed, count):
    """count stereo frames of big-endian samples with no zero frame: packet `seed` of a stream."""
    out = bytearray()
    for i in range(count):
        left = (seed * 7919 + i * 31) % 30000 + 100
        right = -((seed * 104729 + i * 17) % 30000 + 100)
        out += struct.pack(">hh", left, right)
    return bytes(out)


class Helper:
    """One helper process with its game and menu channels."""

    def __init__(self, test, kind, env, before_start=None):
        """before_start(helper) runs after the channels exist and before the helper process starts. env can also
        replace CONKER_FRONT_FD."""
        self.kind = kind
        stack = test.enterContext(ExitStack())
        if kind == "python":
            command = [sys.executable, "-B", str(PLAYER)]
            if oschannel.WINDOWS:
                # The ZIP layout: the helper, oschannel.py and SDL2.dll in one folder.
                work = Path(test.enterContext(tempfile.TemporaryDirectory()))
                for source in (PLAYER, PLAYER.with_name("oschannel.py"), Path(os.environ["CONKER_TEST_SDL2"])):
                    shutil.copy(source, work)
                command = [sys.executable, "-B", str(work / "live_audio.py")]
        else:
            command = [NATIVE]
        pcm, self.game = stack.enter_context(oschannel.socket_pair(audio=True))
        self.menu, menu = stack.enter_context(oschannel.socket_pair(messages=True))
        if before_start:
            before_start(self)
        handle = oschannel.number(menu)
        with oschannel.inherit([handle]) as options:
            self.process = subprocess.Popen(command, stdin=pcm, stderr=subprocess.PIPE, text=True,
                                            env={**os.environ, "CONKER_FRONT_FD": str(handle), **env},
                                            **oschannel.group(), **options)
        test.addCleanup(self.stop)
        pcm.close()
        menu.close()
        self.replies = bytearray()

    def stop(self):
        if self.process.poll() is None:
            self.process.kill()
        self.process.wait(10)
        self.process.stderr.close()

    def drain(self):
        """Read the "ahead" bytes that the helper sent, as the game does before each packet."""
        while oschannel.readable(self.game, 0):
            data = self.game.recv(16)
            if not data:
                return
            self.replies += data

    def send(self, rate, data):
        self.drain()
        self.game.sendall(struct.pack("<I", rate) + data)

    def settled(self, channel):
        """Wait until the helper read every message of the channel. It reads the next one only after it carried out
        the one before, so all but the last are then also carried out."""
        if oschannel.WINDOWS:
            if not KERNEL.FlushFileBuffers(oschannel.number(channel)):  # waits for the reader
                raise ctypes.WinError(ctypes.get_last_error())
            return
        end = time.monotonic() + LIMIT
        while struct.unpack("i", fcntl.ioctl(channel, termios.TIOCOUTQ, bytes(4)))[0]:
            if self.process.poll() is not None or time.monotonic() > end:
                raise AssertionError(f"the helper does not read its channel (status {self.process.poll()})")
            time.sleep(.001)

    def command(self, message):
        """Send a menu command and wait until it applies. The second copy changes nothing: its read shows that the
        first one is carried out."""
        self.menu.sendall(message)
        self.menu.sendall(message)
        self.settled(self.menu)

    def packets(self, *packets):
        """Send packets of (rate, data) and wait until the helper carried them out. The silent frame after them is
        one more packet for the helper's count."""
        for rate, data in (*packets, (packets[-1][0], SILENT)):
            self.send(rate, data)
        self.settled(self.game)

    def written(self):
        return self.output.stat().st_size if self.output.exists() else 0

    def play(self, rate, data):
        """Send one packet to a disk device and wait until the device wrote it, so the next one finds no queue. The
        device writes at its own pace, silence too: after the packet is in the queue, the file grows by the packet,
        by at most two buffers of before (SDL's file keeps up to 4,096 bytes back, and one buffer can be on its way),
        and by the rest of the packet's last buffer."""
        self.packets((rate, data))
        goal = self.written() + len(data) + 4096 + 2 * DEVICE
        end = time.monotonic() + LIMIT
        while self.written() < goal:
            if self.process.poll() is not None or time.monotonic() > end:
                raise AssertionError(f"the disk device does not write (status {self.process.poll()})")
            time.sleep(.002)

    def end_game(self):
        if oschannel.WINDOWS:
            self.game.close()
        else:
            import socket
            self.game.shutdown(socket.SHUT_WR)

    def finish(self, timeout=LIMIT):
        _, log = self.process.communicate(timeout=timeout)
        return self.process.returncode, log


class HelperCases(unittest.TestCase):
    """Each case runs on both helpers. The test fails if either breaks the case or if they differ."""

    def both(self, case, env=None, before_start=None):
        results = {}
        for kind in ("python", "native"):
            with self.subTest(helper=kind):
                helper = Helper(self, kind, dict(SDL_AUDIODRIVER="dummy", **(env or {})), before_start)
                results[kind] = case(helper)
        self.assertEqual(results["python"], results["native"])
        return results["native"]

    def test_packet_edges_and_exit_with_the_menu_open(self):
        def case(helper):
            helper.menu.sendall(b"volume 50")
            started = ""
            for rate, size, count, pace in ((RATE, PACKET, 3, .033), (RATE, 552 * 4, 2, .025), (32000, PACKET, 2, .023)):
                for _ in range(count):
                    helper.send(rate, bytes(size))
                    if not started:
                        # The helper has started: the timed sends do not overtake a slow start (Python under Wine).
                        started = helper.process.stderr.readline()
                    time.sleep(pace)
            time.sleep(.3)
            helper.end_game()  # the menu channel stays open and idle
            status, log = helper.finish()
            log = started + log
            self.assertEqual(status, 0, log)
            self.assertIn(f"{RATE} Hz", log)
            self.assertIn("32000 Hz", log)
            counts = stats(log)
            return status, counts["packets"], counts["short"]
        self.assertEqual(self.both(case), (0, "7", "2"))

    def test_drop_while_paused_then_resume_at_menu_eof(self):
        def case(helper):
            helper.send(RATE, bytes(PACKET))
            self.assertIn(f"{RATE} Hz", helper.process.stderr.readline())  # the helper has started
            helper.command(b"drop")
            # Three packets are discarded before the menu EOF. The marker shows that the helper carried them out. On
            # Windows another thread reads the menu, so the marker itself can come before or after the resume.
            for data in (*[bytes(PACKET)] * 3, MARKER):
                helper.send(RATE, data)
            helper.settled(helper.game)
            helper.menu.close()  # EOF resumes
            # The helper answers only while it plays, when more than 50 ms wait at the device: markers until then.
            helper.drain()
            helper.replies.clear()
            end = time.monotonic() + LIMIT
            while not helper.replies:
                self.assertLess(time.monotonic(), end, "the helper does not resume at the menu EOF")
                helper.send(RATE, MARKER)
                time.sleep(.01)
            for _ in range(2):
                helper.send(RATE, bytes(PACKET))
                time.sleep(.033)
            time.sleep(.3)
            helper.end_game()
            status, log = helper.finish()
            self.assertEqual(status, 0, log)
            counts = stats(log)
            return int(counts["packets"]) - int(counts["short"])
        self.assertEqual(self.both(case), 3)

    def test_exit_at_game_eof_while_paused(self):
        def case(helper):
            helper.menu.sendall(b"keep")
            helper.send(RATE, bytes(PACKET))
            helper.send(RATE, bytes(PACKET))
            time.sleep(.3)
            helper.end_game()
            return helper.finish()[0]
        self.assertEqual(self.both(case), 0)

    def test_bad_command_ends_the_helper_while_the_game_is_idle(self):
        def case(helper):
            helper.menu.sendall(b"volume 101")
            status, log = helper.finish()
            self.assertIn("Volume outside 0 to 100", log)
            return status
        self.assertEqual(self.both(case), 1)

    def test_a_closed_game_at_the_reply_ends_the_stream(self):
        """The game writes two packets and closes its end before the helper starts, so the close comes before any
        reply. The menu's "keep" is also waiting, and on Linux the helper reads the menu first, so the device stays
        paused and the second packet finds the whole first packet queued (more than 50 ms). On Windows a thread reads
        the menu and can be late. The first packet is the largest under the 125 ms drop limit, so even then the
        second packet finds more than 50 ms queued unless the helper stalls for about 70 ms. The "ahead" reply then
        meets the closed game. Without the GameClosed handling the helper prints "Native audio disabled" or a
        traceback."""
        def write_and_close(helper):
            helper.menu.sendall(b"keep")
            helper.game.sendall(struct.pack("<I", RATE) + bytes(RATE * 4 // 8 // 4 * 4))
            helper.game.sendall(struct.pack("<I", RATE) + bytes(PACKET))
            helper.game.close()

        def case(helper):
            status, log = helper.finish()
            self.assertNotIn("disabled", log)
            self.assertNotIn("Traceback", log)
            counts = stats(log)
            return status, counts["packets"], counts["dropped"]
        self.assertEqual(self.both(case, before_start=write_and_close), (0, "2", "0"))

    def test_a_game_that_ends_with_an_unread_answer_is_a_normal_end(self):
        """The game ends, by itself or by a crash, before it reads the helper's last answer. A Linux socket then reports
        ECONNRESET once, before the packets that still wait. The helper must take those packets and end with status 0.
        On Linux the helper stands still while the last packets and the close come, so all of them wait. A Windows pipe
        has no such error."""
        def case(helper):
            helper.command(b"keep")  # the device keeps its queue, so the second packet finds more than 50 ms
            helper.game.sendall(struct.pack("<I", RATE) + bytes(1200 * 4))
            helper.game.sendall(struct.pack("<I", RATE) + bytes(PACKET))
            self.assertTrue(oschannel.readable(helper.game, LIMIT), "the helper sent no answer")
            helper.settled(helper.game)
            if not oschannel.WINDOWS:
                helper.process.send_signal(signal.SIGSTOP)
            for _ in range(2):
                helper.game.sendall(struct.pack("<I", RATE) + bytes(250 * 4))
            helper.game.close()
            if not oschannel.WINDOWS:
                helper.process.send_signal(signal.SIGCONT)
            status, log = helper.finish()
            self.assertEqual(status, 0, log)
            self.assertNotIn("disabled", log)
            counts = stats(log)
            return status, counts["packets"], counts["dropped"]
        self.assertEqual(self.both(case), (0, "4", "0"))

    def test_a_bad_menu_number_ends_the_helper(self):
        """CONKER_FRONT_FD goes through Python's int() before SDL starts. Python prints a traceback that ends in the
        ValueError line, and the native helper prints that line only."""
        def case(helper):
            status, log = helper.finish()
            return status, log.strip().splitlines()[-1]
        self.assertEqual(self.both(case, env=dict(CONKER_FRONT_FD="1x")),
                         (1, "ValueError: invalid literal for int() with base 10: '1x'"))

    @unittest.skipUnless(oschannel.WINDOWS, "a Linux SEQPACKET read cuts a long message to the buffer")
    def test_a_long_menu_message_ends_the_helper(self):
        """A menu message longer than 64 bytes: ERROR_MORE_DATA, which Python raises with ctypes.WinError, so the text
        keeps its final dot."""
        def case(helper):
            helper.menu.sendall(b"x" * 65)
            status, log = helper.finish()
            return status, log.strip().splitlines()[-1]
        self.assertEqual(self.both(case), (1, "Native audio disabled: [WinError 234] More data available."))

    def test_same_samples_reach_the_disk_driver(self):
        """A fixed stream at volume 50, then at 100: the same samples in the same order. One rate only: the disk
        driver starts its file again when a new rate opens a new device."""
        stream = [(RATE, frames(n, 736)) for n in range(12)] + [(RATE, frames(100 + n, 552)) for n in range(6)]

        def case(helper):
            helper.command(b"volume 50")
            for n, (rate, data) in enumerate(stream):
                if n == 12:
                    helper.command(b"volume 100")
                helper.play(rate, data)
            helper.end_game()
            status, log = helper.finish()
            self.assertEqual(status, 0, log)
            counts = stats(log)
            self.assertEqual(counts["dropped"], "0", "the helper dropped a packet that found no queue")
            return Path(helper.output).read_bytes()

        outputs = {}
        for kind in ("python", "native"):
            folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
            helper = Helper(self, kind, dict(SDL_AUDIODRIVER="disk", SDL_DISKAUDIOFILE=str(folder / "device.raw")))
            helper.output = folder / "device.raw"
            outputs[kind] = case(helper)
        expected = {"<": bytearray(), ">": bytearray()}
        for n, (rate, data) in enumerate(stream):
            volume = 50 if n < 12 else 100
            samples = struct.unpack(f">{len(data) // 2}h", data)
            for order in expected:
                expected[order] += struct.pack(f"{order}{len(samples)}h", *(int(s * volume / 100) for s in samples))
        heard = {}
        for kind, raw in outputs.items():
            # The disk driver writes in the device's format (SDL converts the big-endian packets to it if the two
            # differ). Remove the silence (zero frames) that it writes while the queue is empty.
            heard[kind] = b"".join(raw[i:i + 4] for i in range(0, len(raw) - 3, 4) if raw[i:i + 4] != bytes(4))
        self.assertTrue(heard["python"] == heard["native"], "the two helpers wrote different samples")
        order = next((order for order, want in expected.items() if heard["native"] == want), None)
        self.assertIsNotNone(order, f"the samples differ from the stream ({len(heard['native'])} bytes heard)")
        print(f"\ndisk: {len(heard['native']) // 4} frames equal on both helpers and to the stream"
              f" ({'little' if order == '<' else 'big'}-endian in the file)", file=sys.stderr)

    def test_mute_reaches_the_disk_driver_at_once(self):
        """Sound off: a helper that starts muted opens no device and writes nothing. After "unmute" the
        next packet opens one, and after "mute" nothing more reaches the disk driver. Both helpers write the same
        samples: those between the two messages, and nothing else."""
        stream = [(RATE, frames(n, 736)) for n in range(14)]

        def case(helper):
            helper.packets(*stream[:4])
            self.assertFalse(helper.output.exists(), "a muted helper opened a device")
            helper.command(b"unmute")
            for rate, data in stream[4:10]:
                helper.play(rate, data)
            helper.command(b"mute")
            helper.packets(*stream[10:])
            helper.end_game()
            status, log = helper.finish()
            self.assertEqual(status, 0, log)
            counts = stats(log)
            self.assertEqual(counts["packets"], str(14 + 8), log)  # and the 8 silent frames of packets()
            self.assertEqual(counts["dropped"], "0", "the helper dropped a packet that found no queue")
            raw = helper.output.read_bytes()
            return b"".join(raw[i:i + 4] for i in range(0, len(raw) - 3, 4) if raw[i:i + 4] != bytes(4))

        heard = {}
        for kind in ("python", "native"):
            folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
            helper = Helper(self, kind, dict(SDL_AUDIODRIVER="disk", SDL_DISKAUDIOFILE=str(folder / "device.raw"),
                                             CONKER_AUDIO_MUTED="1"))
            helper.output = folder / "device.raw"
            heard[kind] = case(helper)
        self.assertTrue(heard["python"] == heard["native"], "the two helpers wrote different samples")
        wanted = [data for n, (_, data) in enumerate(stream) if 4 <= n < 10]
        expected = {order: b"".join(struct.pack(f"{order}{len(d) // 2}h", *struct.unpack(f">{len(d) // 2}h", d))
                                    for d in wanted) for order in "<>"}
        self.assertIn(heard["native"], expected.values(), f"{len(heard['native'])} bytes heard, not the unmuted part")


def main():
    global NATIVE
    if len(sys.argv) < 2:
        sys.exit("usage: helper_test.py NATIVE_HELPER [unittest arguments]")
    NATIVE = str(Path(sys.argv.pop(1)).resolve())
    unittest.main(verbosity=2)


if __name__ == "__main__":
    main()
