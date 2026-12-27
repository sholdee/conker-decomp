"""Python's answers for the native controller test (pad_trace.cpp): run a case file through live_movie.map_pad,
live_word, Xbox and ReconnectingPad, and front_control.MenuControl's held-button mask, and print one line for each
answer. The native test runs the same file through port/launcher/input and must print the same bytes.

    python3 pad_reference.py CASES [OUTPUT]

SDL is not loaded: a scripted set of controllers stands in for its game controller calls (FakeSDL). The case format
is in cases.txt."""
import ctypes
import hashlib
from pathlib import Path
import struct
import sys

PORT = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(PORT / "tools"), str(PORT / "oracle")]
import front_control  # noqa: E402
from live_movie import ControllerDisconnected, ReconnectingPad, Xbox, live_word, map_pad  # noqa: E402

EDGES = (-32768, -32767, -28673, -16385, -16384, -16383, -4097, -4096, -4095, -4094, -1, 0, 1, 4095, 4096, 4097,
         4098, 16383, 16384, 16385, 28672, 32766, 32767)


def word_text(pad):
    try:
        return f"{live_word(*pad):08x}"
    except ValueError as error:
        return f"error {error}"


def pressed_set(bits):
    return {i for i in range(15) if bits >> i & 1}


class GUID:
    def __init__(self, data):
        self.data = data


class Device:
    def __init__(self, name, guid, controller):
        self.name, self.guid, self.controller = name, bytes.fromhex(guid), controller
        self.pressed, self.axes = 0, [0] * 6
        self.fail_open = False
        self.present = True


class Handle:
    def __init__(self, device):
        self.device = device
        self.open = True


class FakeSDL:
    """The SDL calls of live_movie.Xbox over a list of devices in SDL's index order."""

    def __init__(self, out):
        self.devices, self.handles, self.out = [], [None], out
        self.error = b"no error"

    def SDL_GameControllerUpdate(self):
        pass

    def SDL_NumJoysticks(self):
        return len(self.devices)

    def SDL_IsGameController(self, i):
        return int(self.devices[i].controller)

    def SDL_GameControllerNameForIndex(self, i):
        return self.devices[i].name.encode()

    def SDL_JoystickGetDeviceGUID(self, i):
        return GUID(self.devices[i].guid)

    def SDL_GameControllerOpen(self, i):
        device = self.devices[i]
        if device.fail_open:
            device.fail_open = False
            self.error = b"scripted open failure"
            return None
        self.handles.append(Handle(device))
        return len(self.handles) - 1

    def SDL_GameControllerGetAttached(self, handle):
        return int(bool(handle) and self.handles[handle].open and self.handles[handle].device.present)

    def SDL_GameControllerGetButton(self, handle, button):
        return self.handles[handle].device.pressed >> button & 1

    def SDL_GameControllerGetAxis(self, handle, axis):
        return self.handles[handle].device.axes[axis]

    def SDL_GameControllerClose(self, handle):
        self.handles[handle].open = False

    def SDL_GetError(self):
        return self.error


class Menu:
    """The fields of MenuControl that free_word and _release use."""

    def __init__(self):
        self.held, self.device, self._watch = 0, 0, None

    def stop_watching(self):
        self._watch = None


def release(menu, kind, device, index, value):
    event = front_control.SDL_Event()
    struct.pack_into("=IIiB3xh", event, 0, kind, 0, device, index, value)
    front_control.MenuControl._release(menu, None, ctypes.pointer(event))


def run(lines, out):
    sdl = FakeSDL(out)
    xbox = Xbox.__new__(Xbox)
    xbox.sdl, xbox.handle, xbox.guid = sdl, None, None
    pad = None
    menu = Menu()

    def report(message):
        out(f"report {message}")

    for line in lines:
        words = line.split("#", 1)[0].split()
        if not words:
            continue
        op, args = words[0], words[1:]
        if op == "map":
            result = map_pad(pressed_set(int(args[0], 16)), [int(a) for a in args[1:7]])
            out(f"map {result[0]:04x} {result[1]} {result[2]} {word_text(result)}")
        elif op == "sweep":
            axis = int(args[0])
            digest = hashlib.sha256()
            for value in range(-32768, 32768):
                axes = [0] * 6
                axes[axis] = value
                digest.update(struct.pack("<I", live_word(*map_pad(set(), axes))))
            out(f"sweep {axis} {digest.hexdigest()}")
        elif op == "grid":
            a, b = int(args[0]), int(args[1])
            digest = hashlib.sha256()
            for x in EDGES:
                for y in EDGES:
                    axes = [0] * 6
                    axes[a], axes[b] = x, y
                    digest.update(struct.pack("<I", live_word(*map_pad(pressed_set(0x7fff), axes))))
            out(f"grid {a} {b} {digest.hexdigest()}")
        elif op == "buttons":
            digest = hashlib.sha256()
            for bits in range(1 << 15):
                digest.update(struct.pack("<I", live_word(*map_pad(pressed_set(bits), [0] * 6))))
            out(f"buttons {digest.hexdigest()}")
        elif op in ("plug", "plugjoy"):
            sdl.devices.append(Device(args[0], args[1], op == "plug"))
        elif op == "unplug":
            sdl.devices.pop(int(args[0])).present = False
        elif op == "set":
            device = sdl.devices[int(args[0])]
            device.pressed = int(args[1], 16)
            device.axes = [int(a) for a in args[2:8]]
        elif op == "failopen":
            sdl.devices[int(args[0])].fail_open = True
        elif op == "controllers":
            out("controllers " + " ".join(f"{i}={name}" for i, name in xbox.controllers().items()))
        elif op == "open":
            index = int(args[0])
            try:
                out(f"open {xbox.open(None if index == -1 else index)} guid {xbox.guid}")
            except ValueError as error:
                out(f"error {error}")
        elif op == "sample":
            try:
                buttons, x, y = xbox.sample()
                out(f"sample {buttons:04x} {x} {y}")
            except ControllerDisconnected as error:
                out(f"disconnected {error}")
        elif op == "close":
            xbox.close()
        elif op == "free":
            pad = ReconnectingPad(xbox, report)
            pad.absent = args[0] == "absent"
        elif op == "word":
            out(f"word {pad.word():08x} absent {int(pad.absent)}")
        elif op == "resume":
            # MenuControl._resume with an open controller, without SDL's event watch.
            menu.stop_watching()
            menu.held = xbox.sample()[0]
            menu._watch = True if menu.held else None
            out(f"held {menu.held:04x} watching {int(menu._watch is not None)}")
        elif op == "up":
            release(menu, front_control.SDL_CONTROLLERBUTTONUP, int(args[0]), int(args[1]), 0)
            out(f"held {menu.held:04x} watching {int(menu._watch is not None)}")
        elif op == "axis":
            release(menu, front_control.SDL_CONTROLLERAXISMOTION, int(args[0]), int(args[1]), int(args[2]))
            out(f"held {menu.held:04x} watching {int(menu._watch is not None)}")
        elif op == "freeword":
            word = front_control.MenuControl.free_word(menu, None, int(args[0], 16))
            out(f"freeword {word:08x} held {menu.held:04x} watching {int(menu._watch is not None)}")
        elif op == "invert":
            out(f"invert {front_control.invert_camera_x(int(args[0], 16)):08x}")
        elif op == "freeinvert":
            word = front_control.invert_camera_x(front_control.MenuControl.free_word(menu, None, int(args[0], 16)))
            out(f"freeinvert {word:08x} held {menu.held:04x} watching {int(menu._watch is not None)}")
        else:
            raise ValueError(f"unknown case {op}")


if __name__ == "__main__":
    answers = []
    run(Path(sys.argv[1]).read_text().splitlines(), answers.append)
    text = "".join(f"{line}\n" for line in answers)
    if len(sys.argv) > 2:
        Path(sys.argv[2]).write_text(text, newline="")
    else:
        sys.stdout.buffer.write(text.encode())
