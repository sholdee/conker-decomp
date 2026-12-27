"""SDL input and the input-only movie for original US Conker."""
import ctypes as C
import hashlib
import json
import os
from pathlib import Path
import sys

import route

BUTTONS = {0: 0x8000, 1: 0x4000, 6: 0x1000, 9: 0x0020, 10: 0x0010,
           11: 0x0800, 12: 0x0400, 13: 0x0200, 14: 0x0100}
# The ports of a one-controller movie: port 1 only. A movie's port_mask is the boot answer of the original: the input
# plugin (movie_input.c) marks exactly these ports present before the game boots. N controllers fill ports 1 to N.
PORT_MASK = 1
PORT_MASKS = (1, 3, 7, 15)
# The error byte of a pad that does not answer (CONT_NO_RESPONSE_ERROR). A port that answers has error byte 0.
NO_RESPONSE = 0x08
# The live socket's word for "channel 0 does not answer" (port/include/port/os.h, PORT_LIVE_PAD_ABSENT). A real word never
# has this value: it would need the button bits 0x00C0, which map_pad never sets and check_sample refuses.
ABSENT_WORD = 0xFFFFFFFF
RECOVERY_MOVIE = "recovery.movie.json"
# As port/tools/oschannel.py: the Windows ZIP puts SDL2.dll next to the launcher and this module.
SDL2 = str(Path(__file__).with_name("SDL2.dll")) if os.name == "nt" else "libSDL2-2.0.so.0"


def canonical_json(payload):
    return json.dumps(payload, sort_keys=True, separators=(",", ":"), allow_nan=False).encode() + b"\n"


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def reference_identity(m64p, rom, stamp, state, cpu):
    plugins = ("libmupen64plus.so.2", "mupen64plus-video-angrylion-plus.so",
               "mupen64plus-rsp-cxd4.so", "mupen64plus-audio-sdl.so", "movie-input.so", "mupen64plus.ini")
    return {"emulator": "Mupen64Plus 2.6.0", "cpu_mode": cpu, "test_rom_sha256": sha256(rom),
            "build_stamp_sha256": sha256(stamp), "generated_state_sha256": sha256(state),
            "emulator_files": {name: sha256((m64p / name).read_bytes()) for name in plugins}}


def map_pad(buttons, axes):
    """Return the N64 button mask and signed X/Y after dead zone and scaling."""
    def stick(axis):
        peak = 32767 if axis >= 0 else 32768
        value = max(0, abs(axis) - 4096) * 80 // (peak - 4096)
        return value if axis >= 0 else -value

    mask = sum(BUTTONS.get(button, 0) for button in buttons)
    if axes[4] > 16384:
        mask |= 0x2000
    for value, bit in ((axes[2], 1), (-axes[2], 2), (axes[3], 4), (-axes[3], 8)):
        if value > 16384:
            mask |= bit
    return mask, stick(axes[0]), -stick(axes[1])


def live_word(buttons, x, y):
    """Pack a pad for the native game's live socket (port/src/platform/cont.c): buttons, then the signed X and Y bytes."""
    if buttons & ~0xff3f:
        raise ValueError("noncanonical N64 buttons")
    return (buttons << 16) | ((x & 255) << 8) | (y & 255)


def mupen_word(buttons, x, y):
    """Pack the Linux Mupen BUTTONS union, whose N64 button bytes have reverse order."""
    return (buttons >> 8) | ((buttons & 255) << 8) | ((x & 255) << 16) | ((y & 255) << 24)


def check_port_mask(mask):
    if type(mask) is not int or mask not in PORT_MASKS:
        raise ValueError("invalid physical port mask: the controllers fill ports 1 to N")
    return mask


def port_mask_for(count):
    """The mask of `count` controllers on ports 1 to `count`."""
    if type(count) is not int or not 1 <= count <= 4:
        raise ValueError("record one to four controllers, one for each port")
    return (1 << count) - 1


def pad_errors(mask):
    """The error word of a PADS record (port/oracle/README.md, the record table) for the ports of `mask`: byte i is 0
    for a port that answers and NO_RESPONSE for one that does not."""
    return sum((0 if mask & (1 << port) else NO_RESPONSE) << (8 * port) for port in range(4))


def check_sample(sample, mask=PORT_MASK):
    if not isinstance(sample, (list, tuple)) or len(sample) != 4 or any(type(x) is not int for x in sample):
        raise ValueError("each poll requires a physical port, buttons and two signed axes")
    port, buttons, x, y = sample
    if not 0 <= port < 4:
        raise ValueError("invalid physical port index")
    if not (mask & (1 << port)) and (buttons or x or y):
        raise ValueError("an absent physical port cannot report input")
    if buttons & ~0xff3f or not (-80 <= x <= 80 and -80 <= y <= 80):
        raise ValueError("noncanonical N64 buttons or stick value")


class Movie:
    def __init__(self, identity, parent=None, seed=b"\xff" * 2048, port_mask=PORT_MASK):
        self.port_mask = check_port_mask(port_mask)
        self.parent = parent
        self.seed = seed
        self.identity = identity
        self.polls = []
        self.cursor = 0
        self.end = None
        self.boundary = None

    def record(self, port, pad):
        sample = [port, *pad]
        check_sample(sample, self.port_mask)
        self.polls.append(sample)
        return pad

    def poll(self, port):
        if self.cursor >= len(self.polls):
            raise ValueError(f"emulator asked for input after {self.cursor} movie polls")
        sample = self.polls[self.cursor]
        if port != sample[0]:
            raise ValueError(f"physical port differs at movie poll {self.cursor}")
        self.cursor += 1
        return tuple(sample[1:])

    def check_end(self, frame):
        if self.cursor != len(self.polls):
            raise ValueError(f"replay consumed {self.cursor} of {len(self.polls)} movie polls")
        if frame != self.end["rendered_callback"]:
            raise ValueError("replay stopped at a different rendered callback")

    def mark_boundary(self, frame):
        self.boundary = frame, len(self.polls)

    def save_recovery(self, path, limit):
        if self.boundary is None:
            return None
        frame, poll_count = self.boundary
        self.save(path, frame, "stop", limit, poll_count=poll_count)
        return {"rendered_callback": frame, "poll_count": poll_count}

    def save(self, path, frame, reason, limit, *, poll_count=None):
        polls = self.polls if poll_count is None else self.polls[:poll_count]
        if not polls:
            raise ValueError("no controller polls occurred before stopping")
        payload = {"rom_sha1": route.US_SHA1,
                   "port_mask": self.port_mask, "mapping": "sdl-xbox-n64-v1", "identity": self.identity,
                   "frame_limit": limit,
                   "polls": polls, "end": {"rendered_callback": frame, "poll_count": len(polls),
                                                 "reason": reason}}
        if self.parent is None:
            payload.update(version=2, blank_eeprom_sha256=route.BLANK_SHA256)
        else:
            payload.update(version=3, parent_movie_sha256=self.parent, initial_eeprom=self.seed.hex(),
                           seed_sha256=sha256(self.seed))
        payload["sha256"] = sha256(canonical_json(payload))
        path = Path(path)
        temporary = path.with_suffix(".tmp")
        with temporary.open("xb") as target:
            target.write(canonical_json(payload))
        temporary.rename(path)

    @classmethod
    def load(cls, path, identity=None):
        payload = route.read_json(path)
        if not isinstance(payload, dict) or type(payload.get("version")) is not int or payload["version"] not in (1, 2, 3):
            raise ValueError("unsupported controller movie version")
        version = payload["version"]
        fields = "version rom_sha1 port_mask mapping identity polls end sha256"
        fields += " parent_movie_sha256 initial_eeprom seed_sha256" if version == 3 else " blank_eeprom_sha256"
        if version >= 2:
            fields += " frame_limit"
        route.require_keys(payload, fields, "movie")
        digest = payload.pop("sha256")
        if digest != sha256(canonical_json(payload)):
            raise ValueError("movie digest differs")
        parent = None
        seed = b"\xff" * 2048
        if version == 3:
            parent = payload["parent_movie_sha256"]
            if not isinstance(parent, str) or not route.SHA256.fullmatch(parent):
                raise ValueError("invalid parent movie digest")
            encoded = payload["initial_eeprom"]
            if not isinstance(encoded, str) or len(encoded) != 4096:
                raise ValueError("invalid initial EEPROM length")
            seed = bytes.fromhex(encoded)
            if len(seed) != 2048 or sha256(seed) != payload["seed_sha256"]:
                raise ValueError("initial EEPROM digest differs")
        elif payload["blank_eeprom_sha256"] != route.BLANK_SHA256:
            raise ValueError("blank EEPROM digest differs")
        if (payload["rom_sha1"], payload["mapping"]) != (route.US_SHA1, "sdl-xbox-n64-v1"):
            raise ValueError("movie reference, controller layout or blank boot identity differs")
        mask = check_port_mask(payload["port_mask"])
        if not isinstance(payload["identity"], dict) or (identity is not None and payload["identity"] != identity):
            raise ValueError("movie reference identity differs")
        polls = payload["polls"]
        end = payload["end"]
        if version == 1:
            # The initial local prototype kept the limit in the adjacent route recipe.
            limit = route.recording_recipe(Path(path).with_name("controller-movie.json"))["frames"]
        else:
            limit = payload["frame_limit"]
        route.require_keys(end, "rendered_callback poll_count reason", "movie endpoint")
        if (not isinstance(polls, list) or not polls or type(end["poll_count"]) is not int
                or end["poll_count"] != len(polls) or type(end["rendered_callback"]) is not int
                or type(limit) is not int or not 0 < end["rendered_callback"] <= limit <= 0xffffffff
                or end["reason"] not in ("stop", "limit")
                or (end["reason"] == "limit" and end["rendered_callback"] != limit)):
            raise ValueError("invalid or incomplete movie endpoint")
        for sample in polls:
            check_sample(sample, mask)
        movie = cls(payload["identity"], parent, seed, mask)
        movie.polls = polls
        movie.end = end
        movie.frame_limit = limit
        movie.digest = digest
        return movie


class ControllerDisconnected(ValueError):
    """SDL reports that the selected controller is no longer attached."""


class JoystickGUID(C.Structure):
    _fields_ = [("data", C.c_uint8 * 16)]


class Xbox:
    def __init__(self):
        self.sdl = C.CDLL(SDL2)
        for name, result, args in (
            ("SDL_InitSubSystem", C.c_int, [C.c_uint32]),
            ("SDL_GetError", C.c_char_p, []),
            ("SDL_IsGameController", C.c_int, [C.c_int]),
            ("SDL_GameControllerNameForIndex", C.c_char_p, [C.c_int]),
            ("SDL_GameControllerOpen", C.c_void_p, [C.c_int]),
            ("SDL_GameControllerGetAttached", C.c_int, [C.c_void_p]),
            ("SDL_GameControllerGetButton", C.c_uint8, [C.c_void_p, C.c_int]),
            ("SDL_GameControllerGetAxis", C.c_int16, [C.c_void_p, C.c_int]),
            ("SDL_GameControllerClose", None, [C.c_void_p]),
            ("SDL_JoystickGetDeviceGUID", JoystickGUID, [C.c_int]),
            ("SDL_GetKeyboardState", C.POINTER(C.c_uint8), [C.c_void_p]),
        ):
            fn = getattr(self.sdl, name)
            fn.restype, fn.argtypes = result, args
        if self.sdl.SDL_InitSubSystem(0x2000) != 0:
            raise ValueError(f"could not initialize SDL controllers: {self.error()}")
        self.handle = None
        self.guid = None

    def error(self):
        return self.sdl.SDL_GetError().decode(errors="replace")

    def controllers(self):
        return {i: self.sdl.SDL_GameControllerNameForIndex(i).decode(errors="replace")
                for i in range(self.sdl.SDL_NumJoysticks()) if self.sdl.SDL_IsGameController(i)}

    def open(self, index):
        found = self.controllers()
        if index is None and len(found) == 1:
            index = next(iter(found))
        if not found:
            raise ValueError("no SDL game controllers found. Connect the Xbox controller and run controllers again")
        if index not in found:
            raise ValueError("select an SDL controller index shown by the controllers command")
        self.handle = self.sdl.SDL_GameControllerOpen(index)
        if not self.handle:
            raise ValueError(f"could not open SDL controller {index}: {self.error()}")
        self.guid = self.device_guid(index)
        return found[index]

    def device_guid(self, index):
        return bytes(self.sdl.SDL_JoystickGetDeviceGUID(index).data).hex()

    def reopen(self, preferred):
        """Open the controller with GUID preferred if it is attached, else the first game controller. None if none is."""
        self.sdl.SDL_GameControllerUpdate()  # also finds controllers that SDL has not seen yet
        found = self.controllers()
        if not found:
            return None
        same = [i for i in found if self.device_guid(i) == preferred]
        index = same[0] if same else min(found)
        handle = self.sdl.SDL_GameControllerOpen(index)
        if not handle:
            return None
        self.handle = handle
        self.guid = self.device_guid(index)
        return found[index]

    def sample(self):
        self.sdl.SDL_GameControllerUpdate()
        if not self.sdl.SDL_GameControllerGetAttached(self.handle):
            raise ControllerDisconnected("the selected controller disconnected")
        buttons = {i for i in BUTTONS if self.sdl.SDL_GameControllerGetButton(self.handle, i)}
        axes = [self.sdl.SDL_GameControllerGetAxis(self.handle, i) for i in range(6)]
        return map_pad(buttons, axes)

    def close(self):
        if self.handle:
            self.sdl.SDL_GameControllerClose(self.handle)
            self.handle = None

    def escape(self):
        return bool(self.sdl.SDL_GetKeyboardState(None)[41])  # SDL_SCANCODE_ESCAPE


def open_pads(indexes, factory=Xbox):
    """Open one SDL controller for each port, in port order: indexes[0] on port 1, and so on. Returns the open readers
    and their names. One port may leave its index None when SDL has exactly one controller."""
    indexes = list(indexes) or [None]
    port_mask_for(len(indexes))
    if len(indexes) > 1 and None in indexes:
        raise ValueError("with more than one controller, give each port its SDL index from the controllers command")
    if len(set(indexes)) != len(indexes):
        raise ValueError("each port needs its own SDL controller: an index appears twice")
    pads, names = [], []
    try:
        for index in indexes:
            pad = factory()
            pads.append(pad)
            names.append(pad.open(index))
    except BaseException:
        for pad in pads:
            pad.close()
        raise
    return pads, names


class ReconnectingPad:
    """Free play: a detached controller does not end the game. Until a controller attaches again, each read answers
    ABSENT_WORD, which the game reads as a channel that does not answer (CONT_NO_RESPONSE_ERROR), as on the N64."""

    def __init__(self, xbox, report=None):
        self.xbox = xbox
        self.report = report or (lambda message: print(message, file=sys.stderr, flush=True))
        self.guid = xbox.guid
        self.absent = False

    def _reattach(self):
        name = self.xbox.reopen(self.guid)
        if name is None:
            return False
        self.absent = False
        self.guid = self.xbox.guid
        self.report(f"Controller 1 attached: {name}")
        return True

    def _lost(self):
        self.xbox.close()
        self.absent = True
        self.report("Controller 1 disconnected. The game reads no controller until one attaches again.")

    def word(self):
        if self.absent and not self._reattach():
            return ABSENT_WORD
        try:
            return live_word(*self.xbox.sample())
        except ControllerDisconnected:
            self._lost()
            return ABSENT_WORD

    def poll(self):
        """The open menu (front_control.MenuControl.wait), after its SDL update: word() without the sample. A
        controller that detached is closed and reported, and at a later call an absent port 1 takes a controller that
        attached, with the same messages, so that the menu has its buttons again."""
        if self.absent:
            self._reattach()  # Xbox.reopen updates SDL: an absent port 1 has no other update in the pause
        elif not self.xbox.sdl.SDL_GameControllerGetAttached(self.xbox.handle):
            self._lost()


class InputBridge:
    """The emulator's input plugin asks for each port in turn. In replay, the movie answers. In a recording,
    sample_pad reads the controller of port 1: one callable, or a list of callables for ports 1 to N (the movie's
    port_mask). A port with no controller records a neutral sample."""

    def __init__(self, file, movie, sample_pad):
        self.error = None
        self.disconnect = None
        pads = [sample_pad] if callable(sample_pad) else sample_pad
        if pads is not None and movie.port_mask != port_mask_for(len(pads)):
            raise ValueError("the movie's port mask differs from the recorded controllers")
        self.library = C.CDLL(str(file))
        callback_type = C.CFUNCTYPE(C.c_uint, C.c_int)

        @callback_type
        def get_keys(port):
            if self.error is not None:
                return 0
            try:
                if pads is None:
                    sample = movie.poll(port)
                else:
                    sample = movie.record(port, self.sample_controller(movie, pads, port)
                                          if 0 <= port < len(pads) else (0, 0, 0))
                return mupen_word(*sample)
            except BaseException as error:  # ctypes cannot propagate an exception into GetKeys
                self.error = repr(error)
                return 0

        self.callback = get_keys
        self.library.movie_set_input.argtypes = [callback_type, C.c_uint]
        self.library.movie_set_input.restype = None
        self.library.movie_set_input(get_keys, movie.port_mask)

    def sample_controller(self, movie, pads, port):
        if self.disconnect is None:
            try:
                return pads[port]()
            except ControllerDisconnected:
                self.disconnect = {"first_physical_poll": len(movie.polls) + 1,
                                   "neutral_controller_polls": 0}
                if len(pads) > 1:
                    self.disconnect["physical_port"] = port + 1
        # The core still needs an input word on the way to its next stop boundary. After a disconnect, every port with
        # a controller records neutral samples.
        self.disconnect["neutral_controller_polls"] += 1
        return (0, 0, 0)
