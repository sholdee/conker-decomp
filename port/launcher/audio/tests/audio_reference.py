"""Python's answers for the native sound test (audio_trace.cpp): run a script through live_audio.Player with a
scripted SDL audio queue and clock, and print each SDL call, each reply, each log line and each error. The native test
runs the same script through port/launcher/audio and must print the same bytes.

    python3 audio_reference.py SCRIPT [OUTPUT]

SDL is not loaded. The script format is in script.txt."""
import hashlib
from io import StringIO
from pathlib import Path
import struct
import sys

PORT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(PORT / "tools"))
import live_audio  # noqa: E402

SCRIPTED = b"scripted failure"


def samples(size, seed):
    """size bytes of big-endian stereo samples from a small linear congruential generator (as audio_trace.cpp)."""
    state = seed & 0xFFFFFFFF
    out = bytearray(size)
    for i in range(size):
        state = (state * 1103515245 + 12345) & 0xFFFFFFFF
        out[i] = state >> 16 & 0xFF
    return bytes(out)


class FakeSDL:
    """The SDL calls of live_audio.Player over a model queue: queue adds bytes, the script drains them."""

    def __init__(self, out):
        self.out = out
        self.next_id = 1
        self.queued = {}
        self.fail_open = self.fail_queue = False
        self.error = b""

    def SDL_OpenAudioDevice(self, name, capture, spec, obtained, changes):
        spec = spec._obj
        self.out(f"open freq={spec.freq} format=0x{spec.format:04x} channels={spec.channels} samples={spec.samples}"
                 f" name={name} capture={capture} obtained={obtained} changes={changes}")
        if self.fail_open:
            self.fail_open = False
            self.error = SCRIPTED
            return 0
        device = self.next_id
        self.next_id += 1
        self.queued[device] = 0
        self.out(f"opened {device}")
        return device

    def SDL_QueueAudio(self, device, data, size):
        self.out(f"queue {device} {size} {hashlib.sha256(data).hexdigest()}")
        if self.fail_queue:
            self.fail_queue = False
            self.error = SCRIPTED
            return -1
        self.queued[device] = self.queued.get(device, 0) + size
        return 0

    def SDL_GetQueuedAudioSize(self, device):
        return self.queued.get(device, 0)

    def SDL_PauseAudioDevice(self, device, paused):
        self.out(f"pause {device} {paused}")

    def SDL_ClearQueuedAudio(self, device):
        self.out(f"clear {device}")
        self.queued[device] = 0

    def SDL_CloseAudioDevice(self, device):
        self.out(f"close {device}")
        self.queued.pop(device, None)

    def SDL_GetError(self):
        return self.error


def run(lines, out):
    sdl = FakeSDL(out)
    replies = []
    now = [0.0]
    live_audio.time.monotonic = lambda: now[0]

    def reply(byte):
        result = replies.pop(0) if replies else "ok"
        out(f"reply {byte.hex()} {result}")
        if result == "closed":
            raise live_audio.GameClosed
        return result == "ok"

    log = StringIO()
    stderr = sys.stderr

    def flush_log():
        for line in log.getvalue().splitlines():
            out(f"log {line}")
        log.seek(0)
        log.truncate()

    player = live_audio.Player(sdl, reply)
    for line in lines:
        words = line.split("#", 1)[0].split(maxsplit=1)
        if not words:
            continue
        op, rest = words[0], words[1] if len(words) > 1 else ""
        sys.stderr = log
        try:
            if op == "clock":
                now[0] = float(rest)
            elif op == "drain":
                device = player.device
                sdl.queued[device] = max(0, sdl.queued.get(device, 0) - int(rest))
            elif op == "reply":
                replies.extend(rest.split())
            elif op == "failopen":
                sdl.fail_open = True
            elif op == "failqueue":
                sdl.fail_queue = True
            elif op == "packet":
                rate, size, seed = (int(word) for word in rest.split())
                player.packet(struct.pack("<I", rate) + samples(size, seed))
            elif op == "command":
                player.command(rest.encode())
            elif op == "close":
                player.close()
            elif op == "state":
                out(f"state packets={player.packets} short={player.short} dropped={player.dropped}"
                    f" peak={player.peak} first={player.first_drop} last={player.last_drop}"
                    f" starved={player.starved.count} starved_ms={player.starved.ms} ahead={int(player.device_ahead)}"
                    f" volume={player.volume} queued={sdl.queued.get(player.device, 0)} muted={int(player.muted)}")
            elif op == "volume":
                # adjust_volume over all 65,536 samples at one level: the SHA-256 of the result.
                every = struct.pack(">65536h", *range(-32768, 32768))
                out(f"volume {rest} {hashlib.sha256(live_audio.adjust_volume(every, int(rest))).hexdigest()}")
            else:
                raise SystemExit(f"unknown script line {op}")
        except live_audio.GameClosed:
            out("closed")
        except (OSError, ValueError) as error:
            out(f"error {error}")
        finally:
            sys.stderr = stderr
            flush_log()


if __name__ == "__main__":
    answers = []
    run(Path(sys.argv[1]).read_text().splitlines(), answers.append)
    text = "".join(f"{line}\n" for line in answers)
    if len(sys.argv) > 2:
        Path(sys.argv[2]).write_text(text, newline="")
    else:
        sys.stdout.buffer.write(text.encode())
