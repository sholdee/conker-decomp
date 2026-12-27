"""Start Sloprano 64 from a package: find the player's ROM, start `play` and keep a log of its messages.

    start.py [ROM] [--replay-last] [OPTION OF play]...

ROM is a file name, for example of a ROM that the player drops on the program. Without it, this script takes the ROM
of the last start, then looks for the US ROM next to the program, then asks for it in a file dialog. --replay-last
replays the newest finished session. The Windows package and the Linux package both start here.
"""
import configparser
from datetime import datetime
import hashlib
import os
from pathlib import Path
import platform
import re
import signal
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))  # the embeddable Python does not add it
from oschannel import WINDOWS, logs, program, sessions, show_message
from route import US_SHA1

PRESENTER = program(HERE, "build/front/presenter")
FIELD = re.compile(rb"(?:^Software VI |^)field=(\d+) ")  # one line for each picture, from --trace
WINDOWS_1903 = 18362  # the first build that reads the UTF-8 setting in the game's manifest
ROM_SIZE = 64 << 20  # bytes. A file of another size is never hashed.
EXTENSIONS = (".z64", ".n64", ".v64", ".rom", ".bin")
# Runs without a player at the screen never open a dialog (the same list as message_window in play).
AUTOMATIC = ("--controllers", "--fast", "--frames", "--recover", "--replay", "--replay-last", "--stop-after-pads",
             "--virtual", "-h", "--help")
NO_ROM = """Sloprano 64 needs your own ROM of the US version of the game. The package does not contain it.
Choose the ROM file when Sloprano 64 asks for it, or copy it into this folder{drop}:
  {folder}
The file must be in the big-endian format (.z64). Its SHA-1 is {sha1}."""
WRONG_ROM = """This file is not the ROM of the US version of the game:
  {path}
Choose the US ROM in the big-endian format (.z64). Its SHA-1 is {sha1}."""


def require_windows(build):
    if build < WINDOWS_1903:
        raise ValueError("Sloprano 64 needs Windows 10 version 1903 or newer. "
                         f"This is an older version (build {build}). Install the updates of Windows, then start again.")


def is_us_rom(path):
    """True for the US ROM. False for any other file, and for a file that cannot be read."""
    try:
        if not path.is_file() or path.stat().st_size != ROM_SIZE:
            return False
        with path.open("rb") as file:
            return hashlib.file_digest(file, "sha1").hexdigest() == US_SHA1
    except OSError:
        return False


def find_rom(folder):
    """The US ROM in this folder, under any name, or None."""
    try:
        paths = sorted(folder.iterdir())
    except OSError:
        return None
    return next((path for path in paths if path.suffix.lower() in EXTENSIONS and is_us_rom(path)), None)


def package_root():
    """The folder of the file that the player started. The single .exe and the AppImage name it. Without it this is
    the folder above the program folder."""
    return Path(os.environ["SLOPRANO64_FOLDER"]) if os.environ.get("SLOPRANO64_FOLDER") else HERE.parent


def presenter(presenter_program, *arguments):
    """Run the presenter as a helper: settings.ini belongs to it (port/front/settings.cpp)."""
    options = {"creationflags": 0x08000000} if WINDOWS else {}  # CREATE_NO_WINDOW
    return subprocess.run([presenter_program, *arguments], stdin=subprocess.DEVNULL, capture_output=True,
                          timeout=None if "--choose-rom" in arguments else 10, **options)


def text(output):
    """The presenter's UTF-8 output. On Linux a path keeps bytes that are not UTF-8."""
    return (output.decode("utf-8") if WINDOWS else os.fsdecode(output)).rstrip("\r\n")


def saved_rom(presenter_program):
    """The path that the last start kept, or None."""
    try:
        settings = configparser.ConfigParser(interpolation=None)
        settings.read_string(text(presenter(presenter_program, "--settings").stdout))
        path = settings.get("rom", "path", fallback="")
    except (OSError, subprocess.SubprocessError, UnicodeError, configparser.Error):
        return None
    return Path(path) if path else None


def remember(presenter_program, path, saved):
    """Keep the path of a ROM that the player gave, for the next start. A failure only costs a question next time."""
    path = Path(os.path.abspath(path))
    if path == saved:
        return
    try:
        str(path).encode("utf-8")
    except UnicodeError:  # Linux: settings.ini holds UTF-8 only (port/front/settings.cpp)
        print(f"The path of the ROM is not UTF-8 text, so the next start does not know it: {printable(path)}",
              file=sys.stderr)
        return
    try:
        result = presenter(presenter_program, "--set", f"rom.path={path}")
    except (OSError, subprocess.SubprocessError) as error:
        print(f"Cannot keep the path of the ROM ({error})", file=sys.stderr)
        return
    if result.returncode:
        print(f"Cannot keep the path of the ROM: {result.stderr.decode(errors='replace').strip()}", file=sys.stderr)


def ask(presenter_program):
    """The presenter's file dialog: (0, path), (1, None) for a cancel, or (3, None) if there is no dialog."""
    try:
        result = presenter(presenter_program, "--choose-rom")
    except (OSError, subprocess.SubprocessError):
        return 3, None
    path = text(result.stdout) if result.returncode == 0 else ""
    return (0, Path(path)) if path else (1 if result.returncode == 1 else 3, None)


# The options of play whose value is a file or a folder: their value is never the player's ROM.
PATH_OPTIONS = ("--record", "--replay", "--recover", "--out", "--from-session", "--save")


def given_rom(options):
    """Take the ROM that the player gave out of the options: the first word, or --rom FILE. Only one.

    Windows puts a file that the player drops on a shortcut after the shortcut's own options, so a last word with the
    extension of a ROM file counts too, unless it is the value of an option of PATH_OPTIONS."""
    given = [options.pop(0)] if options and not options[0].startswith("-") else []
    if not given and options and not options[-1].startswith("-") and options[-1].lower().endswith(EXTENSIONS) and \
            (len(options) < 2 or options[-2] not in PATH_OPTIONS + ("--rom",)):
        given.append(options.pop())
    i = 0
    while i < len(options):
        if options[i] == "--rom" and i + 1 < len(options):
            given.append(options.pop(i + 1))
            del options[i]
        elif options[i].startswith("--rom="):
            given.append(options.pop(i).removeprefix("--rom="))
        else:
            i += 1
    if len(given) > 1:
        raise ValueError("Give only one ROM: " + ", ".join(given))
    return Path(given[0]) if given else None


def printable(text):
    """Text for the log and the console. A Linux file name keeps its bytes."""
    return str(text).encode("utf-8", "surrogateescape").decode("utf-8", "replace")


def encoded(text):
    """The bytes of a text for the log. A Linux file name keeps its own bytes."""
    try:
        return text.encode("utf-8", "surrogateescape")
    except UnicodeError:
        return text.encode("utf-8", "backslashreplace")


def choose_rom(options, folder, presenter_program=PRESENTER):
    """The ROM for this start and the other options. A given ROM wins. Then the ROM of the last start, then the US ROM
    next to the program, then a file dialog. A ROM that the player gave or chose is kept for the next start."""
    options = list(options)
    rom, saved = given_rom(options), saved_rom(presenter_program)
    if rom:
        if is_us_rom(rom):
            remember(presenter_program, rom, saved)
        return rom, options  # play checks it and gives the reason
    if saved and is_us_rom(saved):
        return saved, options
    found = find_rom(folder)
    if found:
        return found, options
    drop = ", or drop it on the file of the program" if WINDOWS else ""
    missing = NO_ROM.format(folder=folder, sha1=US_SHA1, drop=drop)
    if any(option.split("=")[0] in AUTOMATIC for option in options):
        raise ValueError(missing)
    while True:
        status, chosen = ask(presenter_program)
        if status == 0 and is_us_rom(chosen):
            remember(presenter_program, chosen, saved)
            return chosen, options
        if status == 0:
            show_message(WRONG_ROM.format(path=chosen, sha1=US_SHA1))
            continue
        # With no display a message window could still find a desktop (SDL tries zenity), so only the console has it.
        if status == 3 and (WINDOWS or os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
            show_message(missing)
        raise ValueError(missing)


def last_movie(base):
    movies = sorted(base.glob("*/native-movie.json"), key=lambda path: path.stat().st_mtime)
    if not movies:
        raise ValueError(f"There is no finished session in {base}")
    return movies[-1]


def pacing(times):
    """The picture rate of a --trace run, from the (seconds, field number) of each picture.

    A field is one refresh of the N64's video, so the rate must be 60 a second. The times are those of the log lines. So
    they include the delay of the pipe, and a slow picture shows as one late line.
    """
    if len(times) < 2:
        return None
    (start, first), (end, last) = times[0], times[-1]
    if last <= first or end <= start:
        return None
    late = [(b - a) - (n - m) / 60 for (a, m), (b, n) in zip(times, times[1:])]
    over = [sum(x > limit for x in late) for limit in (.008, .033)]
    return (f"Pacing: {last - first} fields in {end - start:.1f} s = {(last - first) / (end - start):.3f} a second. "
            f"Late by more than 8 ms: {over[0]}, by more than 33 ms: {over[1]}. "
            f"Worst: {max(late) * 1000:.1f} ms.")


def play(command, log, console):
    """Run play. Copy each line of its output to the console, and with the time in seconds to the log."""
    began, times = time.monotonic(), []
    # The launcher handles Ctrl+C. This process must live on to write the last messages.
    signal.signal(signal.SIGINT, lambda *_: None)
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as child:
        for line in child.stdout:
            now = time.monotonic() - began
            log.write(f"{now:10.3f} ".encode() + line.rstrip(b"\r\n") + b"\n")
            match = FIELD.match(line)
            if match:
                times.append((now, int(match[1])))
            else:
                console.write(line)
                console.flush()
    status = child.returncode
    summary = pacing(times)
    for text in filter(None, (summary, f"Exit status {status}")):
        log.write(text.encode() + b"\n")
    if summary:
        console.write(summary.encode() + b"\n")
        console.flush()
    return status


def play_command(rom, options):
    """play with its message window: a player who started the game with a double-click can close the text window."""
    # UTF-8, as the start program starts start.py: a folder name can have letters that are not in the code page of
    # Windows.
    return [sys.executable, "-X", "utf8", str(HERE / "play"), "--rom", str(rom), "--message-window", *options]


def system():
    return str(sys.getwindowsversion()) if WINDOWS else platform.platform()


def main(args):
    if WINDOWS:
        require_windows(sys.getwindowsversion().build)
    folder = logs()
    folder.mkdir(parents=True, exist_ok=True)
    path = folder / f"{datetime.now():%Y%m%d-%H%M%S}-{os.getpid()}.txt"
    version = HERE / "version.txt"
    with path.open("wb") as log:
        log.write((version.read_bytes() if version.is_file() else b"no version.txt\n") +
                  encoded(f"{system()}\n{args}\n"))
        try:
            rom, options = choose_rom(args, package_root())
            log.write(encoded(f"ROM: {rom}\n"))
            if "--replay-last" in options:
                options[options.index("--replay-last")] = f"--replay={last_movie(sessions(HERE))}"
        except (OSError, ValueError) as error:
            log.write(encoded(f"{error}\nExit status 1\n"))
            print(f"Log: {path}", flush=True)
            raise
        log.flush()
        status = play(play_command(rom, options), log, sys.stdout.buffer)
    print(f"Log: {path}")
    return status


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except (OSError, ValueError) as error:
        sys.exit(str(error))
