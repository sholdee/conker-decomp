"""Launcher side of the menu, in N64 mode and in RT64 play (ADR 0022)."""
import configparser
import ctypes
import re
import struct
import subprocess
import sys

import oschannel
from live_movie import ABSENT_WORD, BUTTONS, ControllerDisconnected, map_pad


SDL_JOYAXISMOTION = 0x600
SDL_CONTROLLERAXISMOTION = 0x650
SDL_CONTROLLERBUTTONUP = 0x652
SDL_CONTROLLERSENSORUPDATE = 0x659
SDL_Event = ctypes.c_uint64 * 7
SDL_EventFilter = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.POINTER(SDL_Event))


def _quiet():
    """Start the presenter as a helper: on Windows without a console window of its own."""
    options = oschannel.group()
    if oschannel.WINDOWS:
        options["creationflags"] = options.get("creationflags", 0) | 0x08000000  # CREATE_NO_WINDOW
    return options


def _settings(presenter, args):
    """Share one snapshot across the launcher's startup decisions."""
    if not hasattr(args, "front_settings"):
        settings = configparser.ConfigParser(interpolation=None)
        settings.read_string(subprocess.check_output([presenter, "--settings"], text=True, timeout=5,
                                                     **_quiet()))
        args.front_settings = settings
    return args.front_settings


# The saved name and the default of each graphics option, as in the settings table of port/front/options.cpp.
# Interpolation is on by default in RT64 play (ADR 0023, step 7). Widescreen changes the game, so it is off.
GRAPHICS = dict(interpolation=("frame_interpolation", True), widescreen=("widescreen", False))


# The frame rate of interpolation (ADR 0023), as in the settings table: 60 by default, or every refresh of
# the display with frame_rate_match_display. The game uses the nearest rate that divides the display's refresh.
FRAME_RATE = ("frame_rate", 60)
MATCH_DISPLAY = ("frame_rate_match_display", False)


def saved_frame_rate(text):
    """A saved rate from 31 to 1000, or None."""
    return int(text) if re.fullmatch(r"[0-9]{2,4}", text) and 31 <= int(text) <= 1000 else None


def play_frame_rate(presenter, args):
    """The saved frame rate of interpolation in frames per second, or "display" for every refresh. The defaults without
    the presenter. play_graphics reports a presenter that fails."""
    (rate_key, rate), (match_key, match) = FRAME_RATE, MATCH_DISPLAY
    if presenter.is_file():
        try:
            settings = _settings(presenter, args)
        except (OSError, subprocess.SubprocessError, UnicodeError, configparser.Error):
            pass
        else:
            match = settings.get("video", match_key, fallback=str(match).lower()) == "true"
            rate = saved_frame_rate(settings.get("video", rate_key, fallback="")) or rate
    return "display" if match else rate


# The resolution of RT64 play, as in the settings table: auto by default, or a fixed 1x to 7x. It changes
# only the picture.
RESOLUTIONS = tuple(f"{n}x" for n in range(1, 8))


def play_resolution(presenter, args):
    """The game's option for the saved resolution, for example ["--resolution=4"]. None for auto, the default, an
    unknown value, without the presenter or with a presenter that fails: play_graphics reports that."""
    if not presenter.is_file():
        return []
    try:
        settings = _settings(presenter, args)
    except (OSError, subprocess.SubprocessError, UnicodeError, configparser.Error):
        return []
    value = settings.get("video", "resolution", fallback="auto")
    return [f"--resolution={value[:-1]}"] if value in RESOLUTIONS else []


def running_values(frame_rate, sound=None, mix=True):
    """The menu rows that change at once whose value a launcher option sets for this run, as "section.key"
    and the text of the value. The window shows these in place of the saved values, and the file keeps its own until
    the player changes the row. frame_rate is --frame-rate: None, "display" or a rate. sound is the sound of the
    helper at the start: None without a helper, else True, or False when it starts muted. mix is False
    when the game has no volume channel (a replay, a recovery, --record, --frames): it then plays its own mix, so the
    Music, Effects and Speech volumes that run are 100. With the channel, the saved volumes run."""
    values = {}
    if frame_rate == "display":
        values = {f"video.{MATCH_DISPLAY[0]}": "true"}
    elif frame_rate is not None:
        values = {f"video.{FRAME_RATE[0]}": str(frame_rate), f"video.{MATCH_DISPLAY[0]}": "false"}
    if sound is not None:
        values["audio.enabled"] = "true" if sound else "false"
        if not mix:
            values.update((key, "100") for key in MIX_KEYS)
    return values


def running_text(values):
    """running_values as the text of CONKER_RUNNING_VALUES, "section.key=value" separated by commas. N64 mode reads
    the file itself, so it gets the running values this way."""
    return ",".join(f"{key}={value}" for key, value in values.items())


# Anti-aliasing in RT64 play, as in the settings table: the saved name, the game's option and the values
# other than off. Both are off by default and change only the picture.
ANTIALIASING = (("msaa", "--msaa", ("2x", "4x", "8x")), ("supersampling", "--supersample", ("2x", "3x", "4x")))


def play_antialiasing(presenter, args):
    """The game's options for the saved anti-aliasing, for example ["--msaa=4"]. None by default, without the presenter
    or with a presenter that fails: play_graphics reports that."""
    if not presenter.is_file():
        return []
    try:
        settings = _settings(presenter, args)
    except (OSError, subprocess.SubprocessError, UnicodeError, configparser.Error):
        return []
    return [f"{option}={value[:-1]}" for key, option, values in ANTIALIASING
            if (value := settings.get("video", key, fallback="off")) in values]


# Camera inversion, as in the settings table: off by default. Free play swaps C left and C right in the
# word that the game gets, after the fixed map sdl-xbox-n64-v1 and after the menu's held buttons. Replays send their
# samples as they are.
INVERT_CAMERA_X = ("invert_camera_x", False)
C_RIGHT, C_LEFT = 0x0001 << 16, 0x0002 << 16


def invert_camera_x(word):
    """The word with C left and C right in each other's place. ABSENT_WORD stays as it is."""
    if word == ABSENT_WORD:
        return word
    return word & ~(C_RIGHT | C_LEFT) | (word & C_RIGHT) << 1 | (word & C_LEFT) >> 1


def play_invert_camera(presenter, args):
    """The saved camera inversion: True or False. Off without the presenter or with a presenter that fails."""
    key, default = INVERT_CAMERA_X
    if not presenter.is_file():
        return default
    try:
        settings = _settings(presenter, args)
    except (OSError, subprocess.SubprocessError, UnicodeError, configparser.Error):
        return default
    return settings.get("input", key, fallback=str(default).lower()) == "true"


def record_sessions(presenter, args):
    """Record sessions of the menu, as in the settings table. False only if the player turned it off:
    Python play runs in development builds, never in a release, so it records by default."""
    if not presenter.is_file():
        return True
    try:
        settings = _settings(presenter, args)
    except (OSError, subprocess.SubprocessError, UnicodeError, configparser.Error):
        return True
    return settings.get("menu", "record_sessions", fallback="default") != "false"


def play_graphics(presenter, args):
    """The saved graphics options that are on, or the defaults without the presenter. Only in-process RT64 play can
    use them."""
    defaults = [name for name, (key, on) in GRAPHICS.items() if on]
    if not presenter.is_file():
        return defaults
    try:
        settings = _settings(presenter, args)
    except (OSError, subprocess.SubprocessError, UnicodeError, configparser.Error) as error:
        print(f"Cannot read RT64 play options ({error}). Using defaults.", file=sys.stderr)
        return defaults
    return [name for name, (key, on) in GRAPHICS.items()
            if settings.get("video", key, fallback=str(on).lower()) == "true"]


def preferences(presenter, args):
    """Call after choosing the recording mode, before filling in command-line defaults."""
    settings = _settings(presenter, args)
    if not (args.record or args.replay or args.recover):
        if args.renderer is None:
            args.renderer = settings["video"]["renderer"]
    return settings.getint("audio", "volume")


class SavedSettings:
    """The settings file for the menu of RT64 play. That menu runs inside the game process, which never opens the
    file (ADR 0022). So the launcher gives it the values and saves its changes, both through the presenter program."""

    def __init__(self, presenter, args):
        self.presenter = presenter
        self.values = {}
        self.changed = {}  # not in the file yet
        self.new = False
        if not presenter.is_file():
            return  # The launcher also works without the C++ presenter. The menu then shows the defaults.
        try:
            saved = _settings(presenter, args)
        except (OSError, subprocess.SubprocessError, UnicodeError, configparser.Error) as error:
            print(f"Cannot read the settings ({error}). The menu shows the defaults.", file=sys.stderr)
        else:
            # The path of the player's ROM is for the start script only. The game process never gets it.
            self.values = {f"{name}.{key}": value for name in saved.sections() if name != "rom"
                           for key, value in saved[name].items()}

    def change(self, text):
        key, equals, value = text.partition("=")
        if not key or not equals:
            raise ValueError("Unrecognized menu setting")
        self.values[key] = self.changed[key] = value
        self.new = True

    def _set(self, changes):
        """Return the status of presenter --set: 0 saved, 2 an unknown setting (nothing saved), others a failure."""
        command = [self.presenter, "--set", *(f"{key}={value}" for key, value in changes.items())]
        try:
            return subprocess.run(command, timeout=5, **_quiet()).returncode
        except (OSError, subprocess.SubprocessError) as error:
            print(f"Cannot save the settings: {error}", file=sys.stderr)
            return 1

    def save(self, last=False):
        """Save the changes since the last call. Return None if there are none, or whether the file has them now.
        With last, also try again the changes that an earlier call could not save."""
        if not (self.new or last and self.changed):
            return None
        self.new = False
        status = self._set(self.changed)
        if status == 2:
            # The presenter refuses all changes for one setting that it does not know. Save the others alone, and
            # drop the unknown one, so that it cannot stop the later saves.
            unknown = False
            for key, value in list(self.changed.items()):
                alone = self._set({key: value})
                if alone == 2:
                    print(f"The presenter does not know the setting {key}. It is not saved.", file=sys.stderr)
                    unknown = True
                if alone in (0, 2):
                    del self.changed[key]
            return not (unknown or self.changed)
        if status == 0:
            self.changed.clear()  # After a failure, the next change and the end of play try all of them again.
        return status == 0


# The Music, Effects and Speech volumes of the shadow mix (ADR 0022), as in the settings table:
# 100 by default. The game takes them on its volume channel (PORT_LIVE_MIX_FD), only in ordinary play.
MIX_KEYS = ("audio.music", "audio.effects", "audio.speech")


def mix_volume(text):
    """A saved or sent volume from 0 to 100 in its plain form, or 100."""
    return int(text) if isinstance(text, str) and re.fullmatch(r"0|[1-9][0-9]?|100", text) else 100


class MixChannel:
    """The launcher's end of the game's volume channel. Each message is "MUSIC EFFECTS SPEECH" in percent. The game
    starts at 100 for each, so the channel carries a message only when the volumes differ from the last ones sent.
    The launcher opens it only in ordinary play: never in a replay, a recovery or with --record.

    The game reads the channel only at the start of an audio task, and it runs none while its menu is open. So a send
    never waits: when the channel is full, the latest volumes wait here, and flush() sends them later (MenuControl
    calls it at each pad boundary). Only the latest volumes count, so the ones that they replace are not sent."""

    def __init__(self, channel):
        self.channel = channel
        self.sent = (100, 100, 100)
        self.pending = None
        if channel is not None:
            channel.setblocking(False)

    def send(self, values):
        volumes = tuple(mix_volume(values.get(key)) for key in MIX_KEYS)
        self.pending = None if volumes == self.sent else volumes
        self.flush()

    def flush(self):
        if self.channel is None or self.pending is None:
            return
        try:
            self.channel.sendall(" ".join(map(str, self.pending)).encode())
        except BlockingIOError:
            return  # full: the game reads it after its menu closes
        except OSError as error:
            print(f"Cannot send the volumes to the game: {error}", file=sys.stderr)
            self.channel = None
            return
        self.sent, self.pending = self.pending, None


PANEL_BUTTONS = (0, 1, 9, 10, 11, 12, 13, 14)  # SDL's A and B, the shoulders (pages), the directional pad


class MenuControl:
    """Call wait() at the pad boundary, before sampling a free pad or sending a movie command.

    The presenter and audio helper each have a separate message channel. The launcher sends "back" to the presenter
    for a Back press on the selected controller, "held" after it stopped the game's controller reads for the menu, and
    "pad BITS" (that controller's buttons) while the menu is open.

    With settings, the menu is in the game's own window (RT64 play). Its channel goes into the game process, but only
    the window uses it. The launcher then also sends each saved value as "set KEY=VALUE" at the start, and "saved" or
    "unsaved" after a change.

    With mix (a MixChannel, ordinary play only), a change of the Music, Effects or Speech volume goes to the game: the
    presenter of N64 mode sends "mix MUSIC EFFECTS SPEECH", the game's window "set audio.music=N" and the like.
    """

    def __init__(self, presenter, audio=None, *, renderer=None, replay=False, volume=100, settings=None, mix=None,
                 running=None):
        self.presenter = presenter
        self.renderer = renderer
        self.audio = audio
        self.replay = replay
        self.settings = settings
        self.mix = mix
        self.pad = None  # the last buttons that the menu got
        # The camera inversion that the menu chose, or None before a change. Play that inverts uses it
        # from the next pad on; --record and replays keep the fixed map.
        self.camera = None
        self.held = 0
        self._watch = None
        self.back = False
        self.told = False  # A failed send was reported.
        if presenter:
            presenter.setblocking(False)
        if audio:
            audio.setblocking(False)
        self._sound(f"volume {volume}".encode())
        if settings:
            # Before the first pause, because a lost focus can open the menu. A row that changes at once shows the
            # value that runs (running_values).
            for key, value in {**settings.values, **(running or {})}.items():
                self._tell(f"set {key}={value}")

    def _sound(self, message):
        if self.audio:
            try:
                self.audio.sendall(message)
            except OSError as error:
                print(f"Native audio control failed: {error}", file=sys.stderr)
                self.audio.close()  # EOF resumes a paused helper if it starts reading again.
                self.audio = None

    def _disconnected(self):
        # A window close can release the socket just before the process exits.
        if self.renderer is not None:
            try:
                if self.renderer.wait(timeout=.25) == 0:
                    return False
            except subprocess.TimeoutExpired:
                pass
        if self.settings:
            raise ConnectionError("The connection to the menu broke")
        raise ValueError("The presenter closed the menu connection unexpectedly")

    def _resume(self, xbox):
        self.stop_watching()
        self.held = 0
        if self.replay or not xbox or not xbox.handle:
            return
        try:
            self.held = xbox.sample()[0]
        except ControllerDisconnected:
            return  # ReconnectingPad handles the disconnect on the next read.
        if self.held:
            sdl = xbox.sdl
            sdl.SDL_GameControllerGetJoystick.argtypes = [ctypes.c_void_p]
            sdl.SDL_GameControllerGetJoystick.restype = ctypes.c_void_p
            sdl.SDL_JoystickInstanceID.argtypes = [ctypes.c_void_p]
            self.device = sdl.SDL_JoystickInstanceID(sdl.SDL_GameControllerGetJoystick(xbox.handle))
            # SDL calls the watch before it tries to queue an event. Even a full
            # queue cannot hide a release and second press between game reads.
            watch = SDL_EventFilter(self._release)
            self._watch = sdl, watch  # Keep the callback alive until SDL removes it.
            sdl.SDL_AddEventWatch(watch, None)

    def finish(self):
        """At the end of play. Also try again the setting changes that an earlier save could not keep."""
        self.stop_watching()
        if self.settings and self.settings.save(last=True) is False:
            print("The last setting changes are not saved.", file=sys.stderr)

    def stop_watching(self):
        if self._watch:
            sdl, watch = self._watch
            sdl.SDL_DelEventWatch(watch, None)
            self._watch = None

    def _release(self, userdata, event):
        # SDL_ControllerButtonEvent and SDL_ControllerAxisEvent share the first four fields.
        kind, _, device, index, value = struct.unpack_from("=IIiB3xh", event.contents)
        if device == self.device:
            if kind == SDL_CONTROLLERBUTTONUP:
                self.held &= ~BUTTONS.get(index, 0)
            elif kind == SDL_CONTROLLERAXISMOTION and index in (2, 3, 4):
                axes = [0] * 6
                axes[index] = value
                mask = {2: 0x03, 3: 0x0c, 4: 0x2000}[index]  # C horizontal, C vertical, Z
                self.held &= ~mask | map_pad((), axes)[0]
        return 1

    def _tell(self, message):
        """Send to the menu in the game's window. If it is gone, the next read reports that."""
        try:
            self.presenter.sendall(message.encode())
        except OSError as error:
            if not self.told:
                print(f"Cannot send to the menu: {error}", file=sys.stderr)
            self.told = True

    def _save(self):
        saved = self.settings.save() if self.settings else None
        if saved is not None:
            self._tell("saved" if saved else "unsaved")

    def _buttons(self, xbox):
        pressed = 0
        if xbox and xbox.handle and not self.replay:
            pressed = sum(1 << i for i in PANEL_BUTTONS if xbox.sdl.SDL_GameControllerGetButton(xbox.handle, i))
        if pressed != self.pad:
            self.pad = pressed
            self._tell(f"pad {pressed:x}")

    def wait(self, xbox=None, stop_requested=None, port1=None):
        """Return False on quit, window close or a stop request during the pause. Replay uses its own pad words.
        While the menu is open, port1() runs after each SDL update: it keeps the controller (ReconnectingPad.poll), so
        that a controller that leaves and comes back during the pause has the menu again."""
        try:
            return self._wait(xbox, stop_requested or (lambda: False), port1)
        finally:
            self._save()

    def _wait(self, xbox, stop_requested, port1):
        paused = False
        pending = False
        reset = False
        while True:
            if self.mix:
                self.mix.flush()  # volumes that waited for room on the game's channel
            # A stop request or the game's end ends the pause only after the messages that already wait, so that a
            # change the window sent just before it still reaches the file.
            if (paused or pending) and stop_requested() and not oschannel.readable(self.presenter, 0):
                return False
            if xbox and not self.replay:
                # Free play samples state directly. Drain both copies of stick
                # motion on every poll, including while the menu is open.
                xbox.sdl.SDL_FlushEvents(SDL_JOYAXISMOTION, SDL_CONTROLLERSENSORUPDATE)
            if xbox and xbox.handle:
                xbox.sdl.SDL_GameControllerUpdate()
                down = bool(xbox.sdl.SDL_GameControllerGetButton(xbox.handle, 4))  # SDL_CONTROLLER_BUTTON_BACK
                if down and not self.back and (paused or not pending):
                    try:
                        self.presenter.sendall(b"back")
                    except (BrokenPipeError, ConnectionResetError):
                        pass  # The read below gets the last messages and then the end.
                    except OSError as error:
                        raise ValueError(f"Cannot send Back to the menu: {error}") from error
                    # With the menu open, the window answers with "close". While it still opens or already closes,
                    # it ignores the press, and the next press must work again.
                    pending = not paused
                self.back = down
            if paused and port1 and not self.replay:
                port1()  # after the update above, or its own when the controller is absent
            if paused:
                self._buttons(xbox)
            if not oschannel.readable(self.presenter, 1 / 60 if paused or pending else 0):
                if paused or pending:
                    # The game's window reports its close on another channel, because it has the menu channel open.
                    if (self.settings and (status := self.renderer.poll()) is not None
                            and not oschannel.readable(self.presenter, 0)):
                        if status:
                            raise ConnectionError(f"The game ended with status {status} while its menu was open")
                        return False
                    self._save()  # Not between the steps of a moving slider.
                    continue
                return True
            try:
                message = self.presenter.recv(64)
            except ConnectionResetError:
                # The other end closed with unread messages. Linux reports this once, before the messages to us that
                # still wait, and these can be changed settings.
                if reset:
                    return self._disconnected()
                reset = True
                continue
            if not message:
                return self._disconnected()
            if message in (b"quit", b"stop"):
                return False
            if message == b"open":
                pending = False
                paused = True
                self._sound(b"keep" if self.replay else b"drop")
                # Both menus take the controller's buttons from here (the presenter of N64 mode too, as in the native
                # launcher). The menu takes this pad as its start, so a button that is already down does nothing
                # there. The messages keep their order, so "pad" always comes before "held".
                self.pad = None
                self._buttons(xbox)
                self._tell("held")
            elif message == b"close":
                paused = pending = False
                self._resume(xbox)
                self._sound(b"resume")
            elif message.startswith(b"set input.invert_camera_x="):
                # At once. The menu of N64 mode saved the file itself.
                if self.settings:
                    self.settings.change(message[4:].decode())
                self.camera = message.endswith(b"=true")
            elif message.startswith(b"volume "):
                self._sound(message)
            elif message.startswith(b"mix "):
                volumes = message[4:].decode("utf-8", "replace").split(" ")
                if len(volumes) != len(MIX_KEYS):
                    raise ValueError("Unrecognized menu command")
                if self.mix:
                    self.mix.send(dict(zip(MIX_KEYS, volumes)))
            elif message.startswith(b"set audio.enabled="):
                # Sound at once: a mute in the helper. The menu of N64 mode saved the file itself.
                if self.settings:
                    self.settings.change(message[4:].decode())
                self._sound(b"unmute" if message.endswith(b"=true") else b"mute")
            elif self._key(message):
                pass
            elif not self.settings and message.startswith(b"set player"):
                # The menu of N64 mode saved a change of the controls itself. The native launcher maps
                # with them; Python play keeps the fixed map sdl-xbox-n64-v1.
                pass
            elif self.settings and message.startswith(b"set "):
                text = message[4:].decode()
                self.settings.change(text)
                if text.startswith("audio.volume="):
                    self._sound(b"volume " + message.partition(b"=")[2])
                elif self.mix and text.partition("=")[0] in MIX_KEYS:
                    self.mix.send(self.settings.values)
            else:
                raise ValueError("Unrecognized menu command")

    @staticmethod
    def _key(message):
        """The keyboard and mouse buttons of player 1 (launcher/keyboard.h): the native launcher reads them. Python
        play reads one controller only, so it takes the messages and leaves them."""
        return message.startswith((b"key ", b"mouse ")) or message == b"keys clear"

    def drain(self):
        """At each read of a recording whose game does not pause for the menu (N64 mode while it records: its window
        keeps the menu closed, and Escape ends the recording). Take the window's key messages that wait, so that the
        window never waits on a full channel. Send nothing and leave Back as it is. Any other message is an error of
        the window, as in wait(). The next read of the game reports the end of the window."""
        for _ in range(256):  # at most the messages that wait now
            if not oschannel.readable(self.presenter, 0):
                return
            try:
                message = self.presenter.recv(64)
            except ConnectionResetError:
                return
            if not message:
                return
            if not self._key(message):
                raise ValueError("Unrecognized menu command")

    def free_word(self, xbox, word):
        """Suppress only buttons held since resume, including Z and C mapped from axes."""
        self.held &= word >> 16 if word != ABSENT_WORD else 0
        if not self.held:
            self.stop_watching()
        return word & ~(self.held << 16)
