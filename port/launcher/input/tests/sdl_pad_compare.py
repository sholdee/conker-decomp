"""The controller through real SDL, Python against native: run virtual.txt through Python's Xbox and ReconnectingPad
(port/oracle/live_movie.py) with a shared SDL 2 through ctypes, run the same script through sdl_pad_test, and compare
the answers line by line. The script's "expect" lines are for the native test alone.

    python3 sdl_pad_compare.py SCRIPT [NATIVE_TEST]     print Python's answers, or compare them with NATIVE_TEST's

CONKER_TEST_SDL2 names the shared SDL 2 (default: live_movie.SDL2, the host's libSDL2-2.0.so.0 or SDL2.dll beside
live_movie.py). Set SDL_JOYSTICK_* or run in a container without input devices, so that no real controller joins."""
import ctypes as C
import os
from pathlib import Path
import subprocess
import sys

PORT = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(PORT / "tools"), str(PORT / "oracle")]
import live_movie  # noqa: E402
from live_movie import ControllerDisconnected, ReconnectingPad, Xbox  # noqa: E402


def python_answers(lines):
    if os.environ.get("CONKER_TEST_SDL2"):
        live_movie.SDL2 = os.environ["CONKER_TEST_SDL2"]
    # tools/play sets these before the launcher starts SDL (oschannel.prepare_environment).
    os.environ.setdefault("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1")
    if os.name == "nt":
        for name in ("SDL_DIRECTINPUT_ENABLED", "SDL_JOYSTICK_WGI", "SDL_JOYSTICK_RAWINPUT"):
            os.environ.setdefault(name, "0")
    xbox = Xbox()
    sdl = xbox.sdl
    # The calls of tools/play's VirtualPad.
    for name, result, args in (
        ("SDL_JoystickAttachVirtual", C.c_int, [C.c_int] * 4),
        ("SDL_JoystickOpen", C.c_void_p, [C.c_int]),
        ("SDL_JoystickSetVirtualButton", C.c_int, [C.c_void_p, C.c_int, C.c_uint8]),
        ("SDL_JoystickSetVirtualAxis", C.c_int, [C.c_void_p, C.c_int, C.c_int16]),
        ("SDL_JoystickClose", None, [C.c_void_p]),
        ("SDL_JoystickDetachVirtual", C.c_int, [C.c_int]),
        ("SDL_PollEvent", C.c_int, [C.c_void_p]),
    ):
        fn = getattr(sdl, name)
        fn.argtypes, fn.restype = args, result
    out = []
    pad = None
    handle = None
    index = -1

    def say(line):
        out.append(line)

    for line in lines:
        if line.startswith("expect "):
            continue
        words = line.split("#", 1)[0].split()
        if not words:
            continue
        op, args = words[0], words[1:]
        if op == "attach":
            index = sdl.SDL_JoystickAttachVirtual(1, 6, 15, 1)
            handle = sdl.SDL_JoystickOpen(index) if index >= 0 else None
            say("attached" if handle else f"attach failed {xbox.error()}")
        elif op == "detach":
            sdl.SDL_JoystickClose(handle)
            handle = None
            say("detached" if sdl.SDL_JoystickDetachVirtual(index) == 0 else "detach failed")
        elif op in ("button", "axis"):
            i, value = int(args[0]), int(args[1])
            call = sdl.SDL_JoystickSetVirtualButton if op == "button" else sdl.SDL_JoystickSetVirtualAxis
            if call(handle, i, value) != 0:
                say(f"{op} failed")
        elif op == "update":
            sdl.SDL_JoystickUpdate()
        elif op == "controllers":
            say(" ".join(["controllers"] + [f"{i}={name}" for i, name in xbox.controllers().items()]))
        elif op == "open":
            i = int(args[0])
            try:
                say(f"open {xbox.open(None if i == -1 else i)}")
            except ValueError as error:
                say(f"error {error}")
        elif op == "sample":
            try:
                buttons, x, y = xbox.sample()
                say(f"sample {buttons:04x} {x} {y}")
            except ControllerDisconnected as error:
                say(f"disconnected {error}")
        elif op == "free":
            pad = ReconnectingPad(xbox, lambda message: say(f"report {message}"))
            pad.absent = args[0] == "absent"
        elif op == "word":
            word = pad.word()
            say(f"word {word:08x} absent {int(pad.absent)}")
        elif op == "removed":
            # play.controller_removed
            event = (C.c_uint64 * 7)()
            found = False
            while sdl.SDL_PollEvent(C.byref(event)):
                if C.c_uint32.from_buffer(event).value == 0x654:
                    found = True
                    break
            say(f"removed {int(found)}")
        else:
            raise SystemExit(f"unknown line {op}")
    xbox.close()
    return out


def main():
    lines = Path(sys.argv[1]).read_text().splitlines()
    python = python_answers(lines)
    if len(sys.argv) < 3:
        print("\n".join(python))
        return 0
    native = subprocess.run([sys.argv[2], sys.argv[1]], capture_output=True, text=True, timeout=120)
    lines = native.stdout.splitlines()
    for n, (a, b) in enumerate(zip(python, lines), 1):
        if a != b:
            print(f"FAIL answer {n}: Python {a!r}, native {b!r}", file=sys.stderr)
            return 1
    if len(python) != len(lines) or native.returncode:
        print(f"FAIL: Python {len(python)} answers, native {len(lines)}, native status {native.returncode}\n"
              f"{native.stderr}", file=sys.stderr)
        return 1
    print(f"sdl_pad_compare: {len(python)} answers equal; native expect lines hold")
    return 0


if __name__ == "__main__":
    sys.exit(main())
