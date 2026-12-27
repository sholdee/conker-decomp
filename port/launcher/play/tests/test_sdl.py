"""The scripted controller of SLOPRANO64_TEST for Python play: the same controller that the native launcher's
ScriptPadApi gives (port/launcher/play/include/launcher/play_script.h), as the SDL library object of live_movie.Xbox.

compare_play.py copies this file into the Python test package and changes three places of the copies: in
live_movie.py Xbox takes library() in place of SDL, in oschannel.py show_message calls show_message() here, and in
native_movie.py the journal's file goes through journal_file() here, when SLOPRANO64_TEST is set. The real files are not
changed.
"""
import ctypes
import os
import signal
import time

SDL_CONTROLLERDEVICEREMOVED = 0x654


def parse(text):
    script = dict(controller=False, name="", guid="03000000000000000000000000000000", inputs=[], attached=[],
                  messages=None, interrupt_at_message=False, journal_delay=0)
    for line in text.splitlines():
        content = line.split("#", 1)[0]
        words = content.split()
        if not words:
            continue
        kind, rest = words[0], content.strip()[len(words[0]):].strip()
        if kind == "controller" and len(words) >= 2:
            script.update(controller=True, name=rest)
        elif kind == "guid" and len(words) == 2 and len(words[1]) == 32:
            script["guid"] = words[1]
        elif kind == "button" and len(words) == 4:
            script["inputs"].append((False, int(words[1]), 1, int(words[2]), int(words[3])))
        elif kind == "axis" and len(words) == 5:
            script["inputs"].append((True, *map(int, words[1:5])))
        elif kind in ("detach", "attach") and len(words) == 2:
            script["attached"].append((int(words[1]), kind == "attach"))
        elif kind == "messages" and len(words) >= 2:
            script["messages"] = rest
        elif kind == "interrupt-at-message" and len(words) == 1:
            script["interrupt_at_message"] = True
        elif kind == "journal-delay" and len(words) == 2 and int(words[1]) >= 0:
            script["journal_delay"] = int(words[1])
        elif kind == "journal-hold" and len(words) == 1:
            pass  # Python play waits for each row: it has no queue
        else:
            raise ValueError(f"SLOPRANO64_TEST: unknown line: {line}")
    return script


class _Function:
    """A stand-in for a ctypes function: Xbox sets restype and argtypes on it."""

    def __init__(self, call):
        self.call = call

    def __call__(self, *args):
        return self.call(*args)


class _Guid:
    def __init__(self, text):
        self.data = bytes.fromhex(text)


class Library:
    def __init__(self, script):
        self.script = script
        self.reads = 0
        self.was_present = True
        self.events = []
        self.handle = 1
        functions = dict(
            SDL_InitSubSystem=lambda flags: 0,
            SDL_GetError=lambda: b"",
            SDL_NumJoysticks=lambda: 1 if self.present() else 0,
            SDL_IsGameController=lambda index: int(index == 0 and self.present()),
            SDL_GameControllerNameForIndex=lambda index: self.script["name"].encode(),
            SDL_GameControllerOpen=lambda index: self.handle if index == 0 and self.present() else None,
            SDL_GameControllerGetAttached=lambda handle: int(bool(handle) and self.present()),
            SDL_GameControllerGetButton=self.button,
            SDL_GameControllerGetAxis=self.axis,
            SDL_GameControllerClose=lambda handle: None,
            SDL_JoystickGetDeviceGUID=lambda index: _Guid(self.script["guid"]),
            SDL_GetKeyboardState=lambda keys: [0] * 512,
            SDL_GameControllerUpdate=self.update,
            SDL_PollEvent=self.poll_event,
            SDL_FlushEvents=lambda first, last: None,
            SDL_GameControllerGetJoystick=lambda handle: handle,
            SDL_JoystickInstanceID=lambda joystick: 0,
            SDL_AddEventWatch=lambda watch, data: None,
            SDL_DelEventWatch=lambda watch, data: None,
        )
        for name, call in functions.items():
            setattr(self, name, _Function(call))

    def read(self):
        return self.reads - 1 if self.reads else 0

    def present(self):
        if not self.script["controller"]:
            return False
        on = True
        for start, attached in self.script["attached"]:
            if start <= self.read():
                on = attached
        return on

    def update(self):
        self.reads += 1
        now = self.present()
        if self.was_present and not now:
            self.events.append(SDL_CONTROLLERDEVICEREMOVED)
        self.was_present = now

    def button(self, handle, button):
        if not (handle and self.present()):
            return 0
        return int(any(not axis and index == button and start <= self.read() < start + count
                       for axis, index, value, start, count in self.script["inputs"]))

    def axis(self, handle, axis):
        value = 0
        if handle and self.present():
            for is_axis, index, level, start, count in self.script["inputs"]:
                if is_axis and index == axis and start <= self.read() < start + count:
                    value = level
        return value

    def poll_event(self, event):
        if not self.events:
            return 0
        kind = self.events.pop(0)
        ctypes.c_uint32.from_buffer(event._obj).value = kind
        return 1


_library = None


def library():
    global _library
    if _library is None:
        with open(os.environ["SLOPRANO64_TEST"], encoding="utf-8") as file:
            _library = Library(parse(file.read()))
    return _library


class _SlowFile:
    """The journal's file on a slow disk: each write call waits first (the script's journal-delay)."""

    def __init__(self, file, seconds):
        self.file, self.seconds = file, seconds

    def write(self, data):
        time.sleep(self.seconds)
        return self.file.write(data)

    def __getattr__(self, name):
        return getattr(self.file, name)


def journal_file(file):
    """native_movie.RecordJournal's file, with the script's journal-delay (the native launcher's
    movie::set_test_write_delay)."""
    delay = library().script["journal_delay"]
    return _SlowFile(file, delay / 1000) if delay else file


def show_message(text):
    """oschannel.show_message with the script's messages line: the text into that file, as the native launcher
    writes it, and no window. Without the line: no window either (False, as when SDL cannot show one)."""
    path = library().script["messages"]
    if path is None:
        return False
    with open(path, "a", encoding="utf-8", newline="") as file:
        file.write(text + "\n\f\n")
    if library().script["interrupt_at_message"]:
        os.kill(os.getpid(), signal.SIGINT)  # a Ctrl+C while the window is open
    return True
