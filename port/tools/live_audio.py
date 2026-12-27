"""Play big-endian stereo AI buffers from the native play launcher."""
import ctypes as C
import os
from pathlib import Path
import select
import socket
import struct
import sys
import threading
import time
import traceback

# Embeddable Python does not put the script directory on sys.path.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import oschannel  # noqa: E402


class StarvedSound:
    """Estimate the silence that the device played before each packet arrived.

    A packet counts as starved when it finds SDL's queue empty and arrives 5 ms or more after the sound queued at
    the last packet ran out. This is an estimate, not a measurement: SDL_GetQueuedAudioSize leaves out the device
    buffer of 512 sample frames (about 23 ms at 22,018 Hz), which may still have been playing. So a starved packet
    may have come before any silence, and ms can overstate the silence by up to one device buffer per packet."""

    def __init__(self):
        self.count = self.ms = 0
        self.last_arrival = self.last_queued = None

    def restart(self):
        """Forget the last packet, as after the device opens."""
        self.last_arrival = None

    def arrive(self, now, queued, rate):
        if queued == 0 and self.last_arrival is not None:
            silence = round((now - self.last_arrival - self.last_queued / (rate * 4)) * 1000)
            if silence >= 5:
                self.count += 1
                self.ms += silence
        self.last_arrival = now

    def left(self, queued):
        """Record the bytes in the queue after this packet was queued or dropped."""
        self.last_queued = queued


class GameClosed(Exception):
    """The game closed its end while the helper sent a reply: the stream has ended."""


class AudioSpec(C.Structure):
    _fields_ = [("freq", C.c_int), ("format", C.c_uint16), ("channels", C.c_uint8),
                ("silence", C.c_uint8), ("samples", C.c_uint16), ("padding", C.c_uint16),
                ("size", C.c_uint32), ("callback", C.c_void_p), ("userdata", C.c_void_p)]


def adjust_volume(data, volume):
    """Keep the packet length and signed big-endian stereo format."""
    if volume == 100:
        return data
    if volume == 0:
        return bytes(len(data))
    samples = struct.unpack(f">{len(data) // 2}h", data)
    return struct.pack(f">{len(samples)}h", *(int(sample * volume / 100) for sample in samples))


def open_sdl():
    sdl = C.CDLL(oschannel.SDL2)
    for name, result, args in (
        ("SDL_InitSubSystem", C.c_int, [C.c_uint32]),
        ("SDL_OpenAudioDevice", C.c_uint32, [C.c_char_p, C.c_int, C.POINTER(AudioSpec), C.POINTER(AudioSpec), C.c_int]),
        ("SDL_QueueAudio", C.c_int, [C.c_uint32, C.c_void_p, C.c_uint32]),
        ("SDL_GetQueuedAudioSize", C.c_uint32, [C.c_uint32]),
        ("SDL_PauseAudioDevice", None, [C.c_uint32, C.c_int]),
        ("SDL_ClearQueuedAudio", None, [C.c_uint32]),
        ("SDL_CloseAudioDevice", None, [C.c_uint32]),
        ("SDL_GetError", C.c_char_p, []),
    ):
        fn = getattr(sdl, name)
        fn.restype, fn.argtypes = result, args
    if sdl.SDL_InitSubSystem(0x10):
        raise OSError(sdl.SDL_GetError().decode(errors="replace"))
    return sdl


class LazySDL:
    """open_sdl at the first SDL call. A muted helper (Sound off) opens no device, so it never loads or
    starts SDL. A failure to load comes at the first device open, as OSError, and ends the helper as before."""

    def __init__(self):
        self._sdl = None

    def __getattr__(self, name):
        if self._sdl is None:
            self._sdl = open_sdl()
        return getattr(self._sdl, name)


class Player:
    """The device state of one helper run. Each call takes one menu command or one packet from the game.

    reply(byte) sends the one-byte "ahead" state back to the game. It returns False if the send must wait for the
    next buffer."""

    def __init__(self, sdl, reply, muted=False):
        self.sdl = sdl
        self.reply = reply
        self.device = self.rate = 0
        self.device_ahead = False
        self.packets = self.short = self.dropped = self.peak = self.first_drop = self.last_drop = 0
        self.starved = StarvedSound()
        self.volume = 100
        self.paused = None
        # Sound off: the game's audio path runs, but no device opens and the packets go nowhere.
        self.muted = muted

    def command(self, message):
        sdl = self.sdl
        if message.startswith(b"volume "):
            value = int(message[7:])
            if not 0 <= value <= 100:
                raise ValueError("Volume outside 0 to 100")
            self.volume = value
            return
        if message in (b"mute", b"unmute"):
            # At once: a mute closes the device and its queue. An unmute opens one at the next packet.
            self.muted = message == b"mute"
            if self.muted and self.device:
                sdl.SDL_CloseAudioDevice(self.device)
                self.device = self.rate = 0
            self.starved.restart()
            return
        if message not in (b"keep", b"drop", b"resume"):
            raise ValueError("Unknown audio command")
        self.paused = None if message == b"resume" else message
        if self.device:
            sdl.SDL_PauseAudioDevice(self.device, int(bool(self.paused)))
            if self.paused == b"drop":
                sdl.SDL_ClearQueuedAudio(self.device)
        self.starved.restart()

    def packet(self, packet):
        sdl = self.sdl
        if self.paused == b"drop":
            return
        new_rate, = struct.unpack_from("<I", packet)
        if self.muted:
            # A device that never falls behind: the game makes no short DMA for it.
            self.packets += 1
            self.short += len(packet) - 4 == 552 * 4
            if self.device_ahead and self.reply(bytes((0,))):
                self.device_ahead = False
            return
        if new_rate != self.rate:
            if self.device:
                sdl.SDL_CloseAudioDevice(self.device)
            self.rate = new_rate
            # AUDIO_S16MSB matches the RSP's DMA bytes. SDL converts for the device.
            spec = AudioSpec(freq=self.rate, format=0x9010, channels=2, samples=512)
            self.device = sdl.SDL_OpenAudioDevice(None, 0, C.byref(spec), None, 0)
            if not self.device:
                raise OSError(sdl.SDL_GetError().decode(errors="replace"))
            print(f"Native audio: {self.rate} Hz signed 16-bit stereo", file=sys.stderr, flush=True)
            sdl.SDL_PauseAudioDevice(self.device, int(bool(self.paused)))
            self.starved.restart()
        rate = self.rate
        size = len(packet) - 4
        self.packets += 1
        self.short += size == 552 * 4
        queued = sdl.SDL_GetQueuedAudioSize(self.device)
        self.starved.arrive(time.monotonic(), queued, rate)
        # SDL and the virtual VI use independent clocks. Request the game's
        # short DMA while more than 50 ms already waits at the device.
        # Leave a full 33 ms DMA between entering and leaving this state.
        ahead = queued > rate * 4 // (60 if self.device_ahead else 20)
        if ahead != self.device_ahead and self.reply(bytes((ahead,))):
            self.device_ahead = ahead  # otherwise retry the transition on the next buffer
        if queued + size <= rate * 4 // 8:
            self.peak = max(self.peak, queued + size)
            if sdl.SDL_QueueAudio(self.device, adjust_volume(packet[4:], self.volume), size):
                raise OSError(sdl.SDL_GetError().decode(errors="replace"))
            self.starved.left(queued + size)
        else:
            self.starved.left(queued)
            self.dropped += 1
            if not self.first_drop:
                self.first_drop = self.packets
            self.last_drop = self.packets

    def close(self):
        if self.packets:
            print(f"Native audio: packets={self.packets} short={self.short} dropped={self.dropped}"
                  f" peak_queued_bytes={self.peak} first_dropped_packet={self.first_drop}"
                  f" last_dropped_packet={self.last_drop} starved={self.starved.count}"
                  f" starved_ms={self.starved.ms}", file=sys.stderr)
            self.packets = 0
        if self.device:
            self.sdl.SDL_CloseAudioDevice(self.device)
            self.device = 0


def muted_at_start():
    """The launcher starts the helper with CONKER_AUDIO_MUTED=1 when the saved Sound choice is off."""
    return os.environ.get("CONKER_AUDIO_MUTED") == "1"


def receive(source):
    """One packet of the game, or b"" at its end (Linux). A game that ends before it reads the last answer, by itself or
    by a crash, leaves ECONNRESET. The socket reports it once, before the packets that still wait: the next read gives
    them, then the end."""
    try:
        return source.recv(0x40004)
    except ConnectionResetError:
        pass
    try:
        return source.recv(0x40004)
    except ConnectionResetError:
        return b""


def play(source, control=None):
    def reply(byte):
        try:
            source.send(byte, socket.MSG_DONTWAIT)
            return True
        except BlockingIOError:
            return False
        except (BrokenPipeError, ConnectionResetError):
            # ConnectionResetError: the game ended and did not read the answer before this one.
            raise GameClosed

    player = Player(LazySDL(), reply, muted=muted_at_start())
    try:
        while True:
            # Control can arrive while the game waits for a controller reply.
            if control and control in select.select([control, source], [], [])[0]:
                message = control.recv(64)
                if not message:
                    control = None
                    message = b"resume"
                player.command(message)
                continue
            packet = receive(source)
            if not packet:
                break
            player.packet(packet)
    except GameClosed:
        pass
    finally:
        player.close()


def play_pipes(source, control=None):
    """Windows: select takes sockets only, so one thread reads each pipe.

    The launcher's pipes are synchronous. Windows runs synchronous I/O on one handle one call at a time, so a write
    or close from another thread would wait while a read blocks. So only this thread uses the game's pipe: it reads
    the packets and sends the "ahead" byte between reads. The game drains the replies before each packet, so the
    one-byte write does not wait. The menu thread uses only the menu pipe. At the game's EOF the helper exits without
    closing the menu pipe; process exit ends the blocked read."""
    lock = threading.Lock()

    def reply(byte):
        try:
            source.sendall(byte)
        except BrokenPipeError:
            raise GameClosed
        return True

    def menu():
        try:
            while True:
                message = control.recv(64)
                with lock:
                    # EOF resumes a paused helper, as on Linux.
                    player.command(message or b"resume")
                if not message:
                    return
        except BaseException as error:
            # As on Linux, a bad command or a failed read ends the helper with status 1.
            if isinstance(error, OSError):
                print(f"Native audio disabled: {error}", file=sys.stderr)
            else:
                traceback.print_exc()
            with lock:
                # Exit before the main thread can use the closed player.
                player.close()
                sys.stderr.flush()
                os._exit(1)

    player = Player(LazySDL(), reply, muted=muted_at_start())
    if control:
        threading.Thread(target=menu, name="menu", daemon=True).start()
    try:
        while packet := source.recv(0x40004):
            with lock:
                player.packet(packet)
    except GameClosed:
        pass
    finally:
        with lock:
            player.close()


if __name__ == "__main__":
    try:
        if oschannel.WINDOWS:
            fd = os.environ.get("CONKER_FRONT_FD")
            # Leave the menu pipe open: see play_pipes.
            play_pipes(oschannel.child_end(0), None if fd is None else oschannel.child_end(int(fd)))
            sys.exit(0)
        with socket.socket(fileno=0) as channel:
            fd = os.environ.get("CONKER_FRONT_FD")
            if fd is None:
                play(channel)
            else:
                with socket.socket(fileno=int(fd)) as control:
                    play(channel, control)
    except OSError as exc:
        sys.exit(f"Native audio disabled: {exc}")
