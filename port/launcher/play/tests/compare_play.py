#!/usr/bin/env python3
"""Compare the native launcher's play role with Python play in package mode.

    compare_play.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --repo REPO --work DIR [--case NAME]
                    [--part K/N]

It makes two packages in DIR: a copy of Python play with its modules and version.txt, and the native program in its
play role (--play-role) with version.txt. Both get a fake presenter (tests/fake_presenter.cpp) and
the fake game (tests/fake_game.cpp) through CONKER_PLAY and CONKER_NATIVE. The copy of live_movie.py takes the
scripted controller of SLOPRANO64_TEST (tests/test_sdl.py) in place of SDL, and the copy of native_movie.py takes the
script's slow journal file (journal-delay); no other Python line changes.

Each case runs once through each package, in a folder of its own with its own HOME, XDG folders and sessions. Then it
compares the exit status, every line of stderr, each child's arguments and variables (FAKEGAME_LOG), and every file
that play wrote (the session folder, the journal, the movie, final.eep, recovery.json, the player's save and its
copies), byte for byte. Paths and the dated session names are written the same way on both sides first. stalls.log
holds times of the machine. It counts only with the long wait that the fake game makes (long_wait), and then only its
name is compared.

The cases with sound need SDL on both sides (Python's sound helper loads libSDL2): they run only with --sdl.
No test opens a window or plays sound: DISPLAY and WAYLAND_DISPLAY are removed, SDL's video driver is offscreen and its
audio driver dummy, and a fake zenity comes first on PATH. The ROM is needed for its SHA-1 check only. Without it the
test ends with 77 (skipped).
"""
import argparse
import contextlib
import difflib
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import parts  # noqa: E402

PYTHON_FILES = {
    "play": "port/tools/play",
    "live_audio.py": "port/tools/live_audio.py",
    "oschannel.py": "port/tools/oschannel.py",
    "player_save.py": "port/tools/player_save.py",
    "front_control.py": "port/tools/front_control.py",
    "live_movie.py": "port/oracle/live_movie.py",
    "native_movie.py": "port/oracle/native_movie.py",
    "orc.py": "port/oracle/orc.py",
    "route.py": "port/oracle/route.py",
    "inputs.py": "tools/dyntrace/inputs.py",
}
SDL_LINE = "        self.sdl = C.CDLL(SDL2)\n"
MESSAGE_LINE = "def show_message(text):\n"
MESSAGE_SPY = (MESSAGE_LINE + '    if __import__("os").environ.get("SLOPRANO64_TEST"):\n'
               '        return __import__("test_sdl").show_message(text)\n'
               '    return sdl_message(text)\n\n\ndef sdl_message(text):\n')
SCRIPTED = ('        self.sdl = (__import__("test_sdl").library() if __import__("os").environ.get("SLOPRANO64_TEST")\n'
            '                    else C.CDLL(SDL2))\n')
HELPER_LINE = "                audio_status = audio.wait(timeout=2)\n"
JOURNAL_LINE = '        self.file = self.path.open("xb", buffering=0)\n'
SLOW_JOURNAL = ('        self.file = self.path.open("xb", buffering=0)\n'
                '        if __import__("os").environ.get("SLOPRANO64_TEST"):\n'
                '            self.file = __import__("test_sdl").journal_file(self.file)\n')
STAMP = re.compile(r"\b\d{8}-\d{6}(-\d+)?\b")
SIDES = ("python", "native")
WINDOWS = os.name == "nt"
EXE = ".exe" if WINDOWS else ""

# A controller that moves: buttons and both sticks change over the first 60 reads.
MOVING = """controller Scripted Pad
button 0 3 4
button 1 9 2
button 11 12 3
axis 0 32767 5 6
axis 1 -20000 14 5
axis 2 30000 20 3
axis 4 32767 24 4
button 0 30 10
axis 0 -12345 33 9
"""
STEADY = "controller Steady Pad\nbutton 0 0 100000\n"
DETACH = MOVING + "detach 18\n"
# C left early, so a live change of the camera has C moves on both sides. C right held from read 5 on, over the words
# where the cases change the row, so a swap that starts one word early or late does not match.
CAMERA = MOVING + "axis 2 -30000 2 2\naxis 2 30000 5 20\n"
SAVE_IMAGE = bytes((i * 7) & 0xFF for i in range(2048))
NO_SOUND = "[audio]\nenabled = false\n"
INVERT = "[input]\ninvert_camera_x = true\n"


def copy(source, target):
    """shutil.copy2 without CopyFile2, which Wine does not have (Python 3.12 calls it on Windows)."""
    target = Path(target)
    if target.is_dir():
        target = target / Path(source).name
    shutil.copyfile(source, target)
    shutil.copymode(source, target)
    return target


class Case:
    def __init__(self, name, args, *, script=None, game="", settings=None, save=None, source=None, prepare=None,
                 sdl=False, status=None, posix=False, home=False, env=None, presenter_race=False,
                 rom_fifo=False, nonroot=False, sigint_ignored=False, mkdir_fails=False, mix=None, pads=None):
        self.name, self.args, self.script, self.game = name, args, script, game
        self.settings, self.save, self.source, self.prepare = settings, save, source, prepare
        self.sdl, self.status, self.posix = sdl, status, posix
        self.home = home  # HOME (USERPROFILE) is the case's own folder: the windows show its paths with ~
        self.env = env or {}  # more variables; {root} is the case's folder
        # The presenter starts, and the launcher stops it at once: its own start line can come or not, on both sides.
        self.presenter_race = presenter_race
        # Linux: the ROM is a FIFO. The launcher waits in the ROM check, the test presses Ctrl+C there, then sends the
        # ROM's bytes.
        self.rom_fifo = rom_fifo
        # root can write a read-only file: the case needs a user without that power (sdl/build.sh runs as root).
        self.nonroot = nonroot
        # Linux: the launcher starts with SIGINT ignored, as from a shell that starts it in the background without job
        # control. Python then keeps the ignore where it has no handler of its own.
        self.sigint_ignored = sigint_ignored
        # The fake game's mkdir= must fail here: its line "mkdir failed: " is expected on both sides, and the game goes
        # on as usual (the fake game makes the folder without an exception).
        self.mkdir_fails = mkdir_fails
        # The volume channel of the shadow mix (ADR 0022): None checks nothing, "silent" requires that no child got
        # PORT_LIVE_MIX_FD, and a text requires the channel and exactly these messages in the fake game's log.
        self.mix = mix
        # (CASE, "same", "swapped" or "swapped from N"): the controller words that the game got (FAKEGAME_LOG.pad)
        # equal those of CASE, or equal them with C left and C right swapped (camera inversion), or equal them up to
        # word N and swapped from it on, with C left or C right in both parts (a live change at the menu message
        # before pad N). CASE runs first.
        self.pads = pads


def bad_rom(root):
    """A ROM file of the wrong size, in a folder below the case's folder."""
    (root / "sub").mkdir()
    (root / "sub/bad.z64").write_bytes(bytes(64))


def bad_programs(root):
    """A conker-play and a conker that the system cannot start: the start fails with an OSError."""
    (root / "sub").mkdir()
    for name in ("conker-play", "conker"):
        program = root / ("sub/" + name + EXE)
        program.write_bytes(b"\0not a program\n")
        program.chmod(0o755)


def readonly_save(root):
    """A save that the player cannot write: the save refuses with a text that ends with the --save option."""
    (root / "data/sloprano64/sloprano64-us.eep").chmod(0o444)


def ctrl_c_in_rom_check(command, root, env, rom):
    """Run with the ROM behind a FIFO: Ctrl+C (SIGINT) while the launcher waits in the ROM check, then the ROM's bytes
    for a launcher that still reads. No bwrap here, so that the signal reaches the launcher itself."""
    import signal
    import threading
    import time
    fifo = root / "rom.fifo"
    os.mkfifo(fifo)
    env = dict(env, CONKER_ROM=str(fifo))
    process = subprocess.Popen(command, cwd=root, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE)

    def feed():
        while process.poll() is None:
            try:
                fd = os.open(fifo, os.O_WRONLY | os.O_NONBLOCK)
            except OSError:  # ENXIO: no reader (yet, or any more)
                time.sleep(.05)
                continue
            os.set_blocking(fd, True)
            try:
                with open(rom, "rb") as src, os.fdopen(fd, "wb") as out:
                    shutil.copyfileobj(src, out)
            except BrokenPipeError:
                pass
            return

    # The launcher waits in the open of the FIFO: the system shows it. A fixed time is too short on a busy computer.
    # wait_for_partner is the name of a function inside the Linux kernel. If another kernel has another name for it,
    # this test ends with the message below.
    def opens():
        for state in Path(f"/proc/{process.pid}/task").glob("*/wchan"):
            with contextlib.suppress(OSError):  # the thread ended
                if state.read_text() == "wait_for_partner":
                    return True
        return False

    limit = time.monotonic() + 60
    while process.poll() is None and not opens():
        if time.monotonic() > limit:
            process.kill()
            raise SystemExit("compare_play: the launcher does not wait for the ROM (no thread in wait_for_partner)")
        time.sleep(.05)
    process.send_signal(signal.SIGINT)
    time.sleep(.5)
    feeder = threading.Thread(target=feed)
    feeder.start()
    stdout, stderr = process.communicate(timeout=300)
    feeder.join()
    fifo.unlink()
    return subprocess.CompletedProcess(command, process.returncode, stdout, stderr)


def truncate_journal(root):
    """A recording that stopped in the middle of a journal line."""
    journal = root / "part/native-partial.jsonl"
    data = journal.read_bytes()
    journal.write_bytes(data[:-20])
    (root / "part/native-movie.json").unlink(missing_ok=True)
    (root / "part/final.eep").unlink(missing_ok=True)


CASES = [
    Case("record", ["--record", "rec", "--fast", "--stop-after-pads", "40"], script=MOVING, game="frames=1000",
         status=0),
    # A game program from before version 6 sends no device changes: both launchers stop with the rebuild text after
    # the movie close grace, and do not wait for ever.
    Case("record-old-game", ["--record", "rec", "--fast", "--stop-after-pads", "40"], script=MOVING,
         game="frames=1000,old=1", status=1),
    Case("record-wide", ["--record", "rec", "--fast", "--widescreen", "--stop-after-pads", "25"], script=MOVING,
         game="frames=1000,view=350:216", status=0),
    # 146:81 is the shape of a 16:9 window, and 16:9 the one of a recording from before version 1.1.0.
    Case("record-wide-16-9", ["--record", "rec", "--fast", "--widescreen", "--stop-after-pads", "25"], script=MOVING,
         game="frames=1000,view=16:9", status=0),
    Case("record-wide-146-81", ["--record", "rec", "--fast", "--widescreen", "--stop-after-pads", "25"], script=MOVING,
         game="frames=1000,view=146:81", status=0),
    Case("record-wide-bad", ["--record", "rec", "--fast", "--widescreen"], script=MOVING,
         game="frames=1000,view=400:216", status=1),
    Case("record-window", ["--record", "rec", "--fast", "--trace"], script=MOVING, game="frames=33", status=0),
    Case("record-detach", ["--record", "rec", "--fast"], script=DETACH, game="frames=1000", status=1),
    Case("record-n64", ["--record", "rec", "--fast", "--renderer", "software"], script=MOVING, game="frames=21",
         status=0),
    Case("record-nocontroller", ["--record", "rec", "--fast"], game="frames=1000", status=1),
    Case("replay", ["--replay", "rec/native-movie.json", "--fast"], game="frames=1000", source=("record", "rec"),
         status=0),
    Case("replay-folder", ["--replay", "rec", "--fast"], game="frames=1000", source=("record-wide", "rec"), status=0),
    # Each file gives its own shape to the game, and its recovery stores the same one.
    Case("replay-wide-16-9", ["--replay", "rec", "--fast"], game="frames=1000", source=("record-wide-16-9", "rec"), status=0),
    Case("replay-wide-146-81", ["--replay", "rec", "--fast"], game="frames=1000", source=("record-wide-146-81", "rec"), status=0),
    # The game starts in another shape: the message has the numbers of both.
    Case("replay-wide-other", ["--replay", "rec", "--fast"], game="frames=1000,wrongview=350:216",
         source=("record-wide-16-9", "rec"), status=1),
    Case("recover-wide-16-9", ["--recover", "part", "--out", "out", "--fast"], game="frames=1000",
         source=("record-wide-16-9", "part"), prepare=truncate_journal, status=0),
    Case("recover-wide-146-81", ["--recover", "part", "--out", "out", "--fast"], game="frames=1000",
         source=("record-wide-146-81", "part"), prepare=truncate_journal, status=0),
    Case("replay-differs", ["--replay", "rec/native-movie.json", "--fast"], game="frames=1000,drift=12",
         source=("record", "rec"), status=1),
    # A game that reports device changes without the audio path is wrong: both launchers stop.
    Case("record-device-silent", ["--record", "rec", "--fast", "--stop-after-pads", "40"], script=MOVING,
         game="frames=1000,devicesilent=1", status=1),
    Case("replay-n64-wide", ["--replay", "rec", "--fast", "--renderer", "software"], game="frames=1000",
         source=("record-wide", "rec"), status=1),
    Case("replay-n64-wide-146-81", ["--replay", "rec", "--fast", "--renderer", "software"], game="frames=1000",
         source=("record-wide-146-81", "rec"), status=1),
    Case("recover", ["--recover", "part", "--out", "out", "--fast"], game="frames=1000", source=("record", "part"),
         prepare=truncate_journal, status=0),
    Case("recover-inside", ["--recover", "part", "--out", "part/out", "--fast"], game="frames=1000",
         source=("record", "part"), status=1),
    Case("free-rt64", ["--frames", "40", "--fast"], game="", status=0),
    # Python's menu (front_control.MenuControl) reads the controller once more for each pad. So does the native one.
    Case("free-rt64-controller", ["--frames", "40", "--fast", "--no-interpolation", "--frame-rate", "120"],
         script=MOVING, status=0),
    Case("free-n64", ["--frames", "40", "--fast", "--renderer", "software", "--frame-rate", "display",
                      "--widescreen"], status=0),
    Case("free-fallback", ["--frames", "30", "--fast"], game="ready=E", status=0),
    Case("free-game-fails", ["--frames", "30", "--fast"], game="exit=5", status=1),
    Case("free-window-error", ["--frames", "40", "--fast"], game="error=10", status=1),
    Case("settings-n64", ["--frames", "20", "--fast", "--no-record"],
         settings="[video]\nrenderer = software\nfullscreen = false\n[audio]\nvolume = 40\n", status=0),
    Case("settings-rt64", ["--frames", "20", "--fast"],
         settings="[video]\nframe_rate = 144\nwidescreen = true\nframe_interpolation = false\n", status=0),
    # Anti-aliasing: RT64 play passes the saved choices, N64 mode none, an unknown value is off.
    Case("settings-antialiasing", ["--frames", "20", "--fast"],
         settings="[video]\nmsaa = 4x\nsupersampling = 2x\n", status=0),
    Case("settings-antialiasing-odd", ["--frames", "20", "--fast", "--no-interpolation"],
         settings="[video]\nmsaa = 16x\nsupersampling = 3x\n", status=0),
    Case("settings-antialiasing-n64", ["--frames", "20", "--fast", "--renderer", "software"],
         settings="[video]\nmsaa = 8x\nsupersampling = 4x\n", status=0),
    # Resolution: RT64 play passes the saved 1x to 7x, N64 mode none, auto and an unknown value none.
    Case("settings-resolution", ["--frames", "20", "--fast"], settings="[video]\nresolution = 4x\n", status=0),
    Case("settings-resolution-odd", ["--frames", "20", "--fast", "--no-interpolation"],
         settings="[video]\nresolution = 8x\n", status=0),
    Case("settings-resolution-auto", ["--frames", "20", "--fast"], settings="[video]\nresolution = auto\n", status=0),
    Case("settings-resolution-n64", ["--frames", "20", "--fast", "--renderer", "software"],
         settings="[video]\nresolution = 7x\n", status=0),
    # Camera inversion: ordinary play and play without a recording swap C left and C right in the word
    # that the game gets, and the movie stores that word. --record and replays keep the fixed map.
    Case("free-moving", ["--frames", "40", "--fast"], script=MOVING, status=0),
    Case("invert-free", ["--frames", "40", "--fast"], script=MOVING, settings=INVERT, pads=("free-moving", "swapped"),
         status=0),
    Case("ordinary-moving", [], script=MOVING, game="frames=30", settings=NO_SOUND, status=0),
    # With the audio path the fake's device changes at pads 1, 4, 7 ... Ordinary play records with it, also with Sound
    # off. Its replay gives the changes back. In the second case the game reports other changes than the movie's.
    Case("replay-device", ["--replay", "rec/native-movie.json", "--fast"], game="frames=1000",
         source=("ordinary-moving", "rec", "sessions/*"), status=0),
    Case("replay-device-differs", ["--replay", "rec/native-movie.json", "--fast"],
         game="frames=1000,devicedrift=4", source=("ordinary-moving", "rec", "sessions/*"), status=1),
    Case("invert-ordinary", [], script=MOVING, game="frames=30", settings=NO_SOUND + INVERT,
         pads=("ordinary-moving", "swapped"), status=0),
    Case("invert-record", ["--record", "rec", "--fast", "--stop-after-pads", "40"], script=MOVING, game="frames=1000",
         settings=INVERT, pads=("record", "same"), status=0),
    Case("invert-replay", ["--replay", "rec/native-movie.json", "--fast"], game="frames=1000", settings=INVERT,
         source=("record", "rec"), pads=("replay", "same"), status=0),
    # The automatic recording of ordinary play with inversion on, replayed with the setting off: the game gets the
    # swapped words that the movie stores, and the replay is exact.
    Case("invert-automatic-replay", ["--replay", "rec/native-movie.json", "--fast"], game="frames=1000",
         settings="[input]\ninvert_camera_x = false\n", source=("invert-ordinary", "rec", "sessions/*"),
         pads=("invert-ordinary", "same"), status=0),
    # Live camera inversion: the menu's change applies from the next pad on, in free and ordinary play,
    # both ways. A replay keeps its recorded words. A menu message moves the script's controller reads, so each case
    # compares with the same run that changes another setting at the same pad.
    Case("moving-set", ["--frames", "40", "--fast"], script=CAMERA, game="menu=8:set video.widescreen=false",
         status=0),
    Case("invert-live", ["--frames", "40", "--fast"], script=CAMERA, game="menu=8:set input.invert_camera_x=true",
         pads=("moving-set", "swapped from 8"), status=0),
    Case("invert-moving-set", ["--frames", "40", "--fast"], script=CAMERA, settings=INVERT,
         game="menu=8:set video.widescreen=false", pads=("moving-set", "swapped"), status=0),
    Case("invert-live-off", ["--frames", "40", "--fast"], script=CAMERA, settings=INVERT,
         game="menu=8:set input.invert_camera_x=false", pads=("invert-moving-set", "swapped from 8"), status=0),
    Case("ordinary-moving-set", [], script=CAMERA, game="frames=30,menu=8:set video.widescreen=false",
         settings=NO_SOUND, status=0),
    Case("invert-live-ordinary", [], script=CAMERA, game="frames=30,menu=8:set input.invert_camera_x=true",
         settings=NO_SOUND, pads=("ordinary-moving-set", "swapped from 8"), status=0),
    Case("invert-live-replay", ["--replay", "rec/native-movie.json", "--fast"],
         game="frames=1000,menu=5:set input.invert_camera_x=true", source=("record", "rec"), pads=("replay", "same"),
         status=0),
    # The Original preset: --original is --renderer software, and the later of the two wins.
    Case("original", ["--frames", "20", "--fast", "--original"],
         settings="[video]\nwidescreen = true\nresolution = 4x\n", status=0),
    Case("original-then-rt64", ["--frames", "20", "--fast", "--original", "--renderer", "rt64"], status=0),
    Case("rt64-then-original", ["--frames", "20", "--fast", "--renderer", "rt64", "--original"], status=0),
    Case("usage-original-value", ["--original=yes"], status=2),
    Case("ordinary-nocontroller", [], game="frames=20,saveevery=3",
         settings="[audio]\nenabled = false\n", status=0),
    Case("ordinary-controller", [], script=STEADY, game="frames=30,saveevery=4",
         settings="[audio]\nenabled = false\n", save=SAVE_IMAGE, status=0),
    Case("ordinary-blank-save", ["--no-save"], script=STEADY, game="frames=12,saveevery=4",
         settings="[audio]\nenabled = false\n", status=0),
    # The message windows (--message-window, ordinary play only).
    Case("window-game-fails", ["--message-window"], game="frames=20,exit=5", settings=NO_SOUND, status=1),
    Case("window-game-dies", ["--message-window"], script=STEADY, game="frames=1000,die=9,exit=3",
         settings=NO_SOUND, status=1),
    Case("window-fallback", ["--message-window"], game="ready=E,frames=20", settings=NO_SOUND, status=0),
    Case("window-save-notice", ["--message-window"], game="frames=12", settings=NO_SOUND, save=b"damaged", status=0),
    Case("window-window-error", ["--message-window"], script=STEADY, game="frames=1000,error=7",
         settings=NO_SOUND, status=1),
    Case("window-save-notice-home", ["--message-window"], game="frames=12", settings=NO_SOUND, save=b"damaged",
         home=True, status=0),
    Case("window-missing-rom", ["--message-window", "--rom", "nothing/missing.z64"], settings=NO_SOUND, status=1),
    Case("window-bad-rom", ["--message-window", "--rom", "sub/bad.z64"], settings=NO_SOUND, prepare=bad_rom, status=1),
    Case("window-bad-play", ["--message-window"], game="frames=12", settings=NO_SOUND, prepare=bad_programs,
         env={"CONKER_PLAY": "{root}/sub/conker-play" + EXE}, status=0),
    Case("window-missing-play", ["--message-window"], game="frames=12", settings=NO_SOUND,
         env={"CONKER_PLAY": "{root}/nothing/conker-play" + EXE}, status=0),
    Case("window-bad-native", ["--message-window", "--renderer", "software"], settings=NO_SOUND, prepare=bad_programs,
         env={"CONKER_NATIVE": "{root}/sub/conker" + EXE}, presenter_race=True, status=1),
    # Only the native launcher allows Fast camera response. A variable from outside reaches no game.
    Case("play-outside-fast-camera", ["--fast", "--frames", "8", "--no-interpolation"], settings=NO_SOUND,
         env={"CONKER_FAST_CAMERA": "1"}, status=0),
    # N64 mode without a desktop: the presenter's status 4 names the reason (port/front/presenter_status.h).
    Case("window-no-desktop", ["--message-window", "--renderer", "software"], game="frames=12", settings=NO_SOUND,
         env={"FAKEPRESENTER_EXIT": "4"}, status=1),
    # The presenter ends with an error during play: the message and the crash report. The game waits before pad 4 until
    # the launcher stops it, so both sides send the same number of pads at any speed.
    Case("window-presenter-fails", ["--message-window", "--renderer", "software"], game="frames=20,nap=4:60000",
         settings=NO_SOUND, env={"FAKEPRESENTER_EXIT": "1", "FAKEPRESENTER_AFTER": "1500"}, status=1),
    Case("window-save-readonly", ["--message-window"], settings=NO_SOUND, save=bytes(range(256)) * 8,
         prepare=readonly_save, nonroot=True,
         home=True, posix=True, status=1),
    Case("window-automatic", ["--message-window", "--frames", "20"], game="exit=5", settings=NO_SOUND, status=1),
    # The menu of the game's window (RT64): the fake game sends a batch of messages before a pad.
    Case("menu-settings", [], script=STEADY,
         game="frames=30,saveevery=5,menu=5:open+set audio.volume=40+set video.widescreen=true+close",
         settings=NO_SOUND, status=0),
    Case("menu-unknown", ["--frames", "30", "--fast"],
         game="menu=3:open+set video.bogus=1+set audio.volume=70+close;9:open+set video.fullscreen=false+close",
         status=0),
    # The bad setting comes alone: after "open" the launcher sends "pad", and the kill after the error races the
    # fake window's log of it.
    Case("menu-bad-setting", ["--frames", "30", "--fast"], game="menu=3:set novalue", status=1),
    Case("menu-bad-command", ["--frames", "30", "--fast"], game="menu=3:hello", status=1),
    Case("menu-quit", ["--frames", "100", "--fast"], game="menu=10:quit", status=0),
    Case("menu-stop", ["--frames", "100", "--fast"], game="menu=10:open+stop", status=0),
    Case("menu-replay", ["--replay", "rec", "--fast"], game="frames=1000,menu=4:open+close",
         source=("record", "rec"), status=0),
    Case("menu-back", ["--frames", "30", "--fast"], script="controller Back Pad\nbutton 4 6 3\nbutton 4 20 2\n",
         status=0),
    Case("menu-held", [], script=STEADY, game="frames=30,menu=6:open+close", settings=NO_SOUND, status=0),
    # The shoulder buttons change the menu's page: the window gets them in "pad".
    Case("menu-shoulders", [],
         script="controller Shoulder Pad\nbutton 9 0 100000\nbutton 10 2 100000\nbutton 12 4 100000\n",
         game="frames=30,menu=3:open+close;8:open+close", settings=NO_SOUND, status=0),
    Case("menu-held-free", ["--frames", "30", "--fast"], script=MOVING, game="menu=4:open+close;12:open+close",
         status=0),
    # Ctrl+C (Linux): the fake game sends SIGINT to the launcher.
    # A settings file with lines that Settings warns about, then a change from the menu. On Windows Python's
    # presenter --set shows none of its lines (front_control._quiet); on Linux it shows them.
    Case("ini-unknown", ["--frames", "30", "--fast"], settings="[audio]\nenabled = false\n[video]\nbogus = 1\n",
         game="menu=3:open+set audio.volume=70+close", status=0),
    Case("ini-malformed", ["--frames", "30", "--fast"],
         settings="[audio]\nenabled = false\nnonsense line\n[video]\nfullscreen = maybe\n",
         game="menu=3:open+set video.widescreen=true+close", status=0),
    Case("ini-badvalue", ["--frames", "30", "--fast"], settings="[audio]\nvolume = abc\n",
         game="menu=3:open+set audio.volume=55+close", status=0),
    Case("ini-crlf-bom", ["--frames", "30", "--fast"], settings="\ufeff[audio]\r\nvolume = 50\r\n",
         game="menu=3:open+set video.widescreen=true+close", status=0),
    Case("ini-duplicate", ["--frames", "30", "--fast"], settings="[audio]\nvolume = 50\nvolume = 60\n",
         game="menu=3:open+set audio.volume=61+close", status=0),
    Case("ini-oldinterp", ["--frames", "30", "--fast"], settings="[video]\ninterpolation = false\n",
         game="menu=3:open+set video.frame_interpolation=false+close", status=0),
    Case("ini-large", ["--frames", "30", "--fast"], settings="[video]\n" + "# pad\n" * 12000,
         game="menu=3:open+set video.widescreen=true+close", status=0),
    # Edges of the menu's messages.
    Case("menu-edge", ["--frames", "30", "--fast"],
         game="menu=3:open+set audio.volume=+set x.y=b=c+set video.widescreen=true+set z.w=2+close;"
              "8:open+set video.widescreen=false+close", status=0),
    # A setting with no name, with the menu open: the error ends play (fake_game.cpp sends it after "held").
    Case("menu-eqkey", ["--frames", "30", "--fast"], game="menu=3:open+set =x+close", status=1),
    Case("menu-unknown-only", ["--frames", "30", "--fast"], game="menu=3:open+set q.r=1+close;6:open+set q.s=2+close",
         status=0),
    Case("menu-volume-msg", ["--frames", "30", "--fast"], game="menu=3:open+volume 20+close", status=0),
    Case("menu-replay-quit", ["--replay", "rec", "--fast"], game="frames=1000,menu=4:open+quit",
         source=("record", "rec"), status=1),
    # Ctrl+C (Linux) with the menu open, and at a message window. The reads go on while the menu is open, so a steady
    # controller: the menu then gets the same buttons if a busy machine sends the Ctrl+C late.
    Case("menu-ctrlc", [], script=STEADY, game="frames=1000,menu=8:open+set video.widescreen=true+sigint",
         settings=NO_SOUND, posix=True, status=0),
    Case("menu-ctrlc-free", ["--frames", "60", "--fast"], script=STEADY, game="menu=8:open+sigint", posix=True,
         status=130),
    Case("window-ctrlc-notice", ["--message-window"], script=STEADY + "interrupt-at-message\n",
         game="frames=40,saveevery=4", settings=NO_SOUND, save=b"damaged", posix=True, status=130),
    Case("window-ctrlc-notice-norec", ["--message-window", "--no-record"], script=STEADY + "interrupt-at-message\n",
         game="frames=40", settings=NO_SOUND, save=b"damaged", posix=True,
         status=130),
    Case("interrupt-record", ["--record", "rec", "--fast"], script=MOVING, game="frames=1000,interrupt=15",
         posix=True),
    Case("interrupt-replay", ["--replay", "rec", "--fast"], game="frames=1000,interrupt=10",
         source=("record", "rec"), posix=True),
    Case("interrupt-free", ["--frames", "100", "--fast"], game="interrupt=10", posix=True),
    Case("interrupt-ordinary", [], script=STEADY, game="frames=1000,interrupt=12",
         settings="[audio]\nenabled = false\n", posix=True),
    # The same Ctrl+C with SIGINT ignored from the start: free play goes on to its end, and a recording still stops at
    # the first Ctrl+C, because its own handler replaces the ignore.
    Case("interrupt-free-ignored", ["--frames", "100", "--fast"], game="interrupt=10", posix=True,
         sigint_ignored=True, status=0),
    Case("interrupt-record-ignored", ["--record", "rec", "--fast"], script=MOVING, game="frames=1000,interrupt=15",
         posix=True, sigint_ignored=True),
    # Record sessions is off: ordinary play records nothing and says how to turn the row on.
    # --stop-after-pads ends a recording, so it records.
    Case("record-off", [], script=STEADY, game="frames=40,saveevery=4,menu=8:open+set menu.record_sessions=true+close",
         settings=NO_SOUND + "[menu]\nrecord_sessions = false\n", status=0),
    Case("record-off-stop", ["--message-window"], script=STEADY, game="frames=1000,error=9",
         settings=NO_SOUND + "[menu]\nrecord_sessions = false\n", status=1),
    Case("record-off-pads", ["--stop-after-pads", "12"], script=STEADY, game="frames=1000",
         settings=NO_SOUND + "[menu]\nrecord_sessions = false\n", status=0),
    # The player's save without a recording, in ordinary play: no --frames, --fast or --no-save (the end of the save
    # needs no session folder).
    Case("no-record-save", ["--no-record"], script=STEADY, game="frames=12,saveevery=4", settings=NO_SOUND, status=0),
    # The last save is lost: from pad 1 the save's .tmp path is a folder, so each write of the save fails. With
    # another error on its way out (Ctrl+C, the game's error) play only prints the loss, and that error ends play.
    Case("saveloss-interrupt", ["--no-record"], script=STEADY,
         game="frames=2000,saveevery=3,mkdir=1:{save}/sloprano64-us.eep.tmp,interrupt=60", settings=NO_SOUND,
         posix=True, status=130),
    Case("saveloss-error", [], script=STEADY,
         game="frames=2000,saveevery=3,mkdir=1:{save}/sloprano64-us.eep.tmp,error=30", settings=NO_SOUND, status=1),
    Case("saveloss-end", ["--no-record"], script=STEADY,
         game="frames=40,saveevery=3,mkdir=1:{save}/sloprano64-us.eep.tmp", settings=NO_SOUND, status=1),
    # The fake game itself: a folder whose parent is missing cannot be made. The game writes the reason into its log
    # and plays on, so free play ends with status 0. A fake game that throws would end play with a crash.
    Case("fake-mkdir-fails", ["--frames", "10", "--fast"], game="frames=10,mkdir=1:{save}/no such folder/x", status=0,
         mkdir_fails=True),
    Case("interrupt-rom-check", ["--record", "rec", "--fast"], script=MOVING, game="frames=1000", rom_fifo=True,
         posix=True, status=130),
    Case("interrupt-recover", ["--recover", "part", "--out", "out", "--fast"], game="frames=1000,interrupt=9",
         source=("record", "part"), prepare=truncate_journal, posix=True),
    Case("no-rom", ["--rom", "missing.z64", "--frames", "5"], status=1),
    Case("not-the-rom", ["--rom", "script.txt", "--frames", "5"], script="", status=1),
    Case("record-exists", ["--record", "rec", "--fast"], script=MOVING, source=("record", "rec"), status=1),
    Case("usage-stop", ["--stop-after-pads", "0", "--record", "x"], status=2),
    Case("usage-recover", ["--recover", "x"], status=2),
    Case("usage-frames", ["--record", "x", "--frames", "3"], status=2),
    Case("usage-frames-zero", ["--frames", "0"], status=2),
    Case("usage-record-frames-zero", ["--record", "rec", "--frames", "0"], status=2),  # 0 is no --frames for Python
    # argparse takes a negative number as an option's value, and after "--" every word is positional.
    Case("usage-frames-negative", ["--frames", "-1"], status=2),
    Case("usage-dash-help", ["--", "--help"], status=2),
    Case("usage-dash-fast", ["--frames", "3", "--", "--fast"], status=2),
    # With sound: Python's helper needs SDL.
    Case("record-sound", ["--record", "rec", "--stop-after-pads", "30"], script=MOVING, game="frames=1000",
         sdl=True, status=0),
    Case("free-sound", ["--frames", "30"], sdl=True, status=0),
    Case("free-sound-n64", ["--frames", "30", "--renderer", "software"], sdl=True, status=0),
    Case("ordinary-sound", [], script=STEADY, game="frames=20,saveevery=5", sdl=True, status=0, mix=""),
    # The Music, Effects and Speech volumes (ADR 0022): the game gets them in ordinary play only. The saved volumes go
    # first, then each change from the menu. A replay, a recovery and --record never open the channel, also when a
    # menu sends a change (the replay's menu shows the rows disabled, but a window could still send one).
    Case("mix-ordinary", [], script=STEADY,
         game="frames=30,saveevery=5,menu=5:open+set audio.music=40+set audio.speech=0+set audio.volume=90+close",
         settings="[audio]\neffects = 30\n", sdl=True, status=0, mix="100 30 100\n40 30 100\n40 30 0\n"),
    Case("mix-no-record", ["--no-record"], game="frames=30,menu=4:open+set audio.effects=100+close",
         settings="[audio]\neffects = 30\nspeech = 101\n", sdl=True, status=0, mix="100 30 100\n100 100 100\n"),
    # N64 mode: the presenter's menu sends "mix M E S" (FAKEPRESENTER_MENU), and a bad one is an error.
    Case("mix-n64", ["--renderer", "software", "--no-record"], game="frames=30", settings="[audio]\nmusic = 0\n",
         env={"FAKEPRESENTER_MENU": "open+mix 40 100 7+mix 40 100 7+close"}, sdl=True, status=0,
         mix="0 100 100\n40 100 7\n"),
    # Sound off keeps the game's audio path, the mixer and the volume channel, and starts the helper muted.
    # A muted helper opens no device, so this case needs no SDL and runs in each build.
    Case("sound-off-path", ["--no-record"], game="frames=20", settings=NO_SOUND, status=0, mix=""),
    # Sound off is a mute in the sound helper, after the shadow mix. The game still gets the saved volumes
    # and each change, so that Sound on plays at the chosen volumes.
    Case("mix-muted", ["--no-record"],
         game="frames=30,menu=4:open+set audio.effects=30+set audio.enabled=true+set audio.speech=7+close",
         settings="[audio]\nenabled = false\nmusic = 40\n", sdl=True, status=0,
         mix="40 100 100\n40 30 100\n40 30 7\n"),
    Case("mix-muted-n64", ["--renderer", "software", "--no-record"], game="frames=30",
         settings="[audio]\nenabled = false\nmusic = 40\n",
         env={"FAKEPRESENTER_MENU": "open+mix 40 30 100+set audio.enabled=true+set audio.enabled=false+close"},
         sdl=True, status=0, mix="40 100 100\n40 30 100\n"),
    # The bad case saves no volume: the launcher stops the game at the error, and a message sent at the start could
    # reach the fake game's log or not, by timing. The game asks for no pad before the presenter sent its messages
    # (fake_game.cpp, wait_for_presenter()), so it gets none on both sides.
    Case("mix-n64-bad", ["--renderer", "software", "--no-record"], game="frames=1000",
         env={"FAKEPRESENTER_MENU": "open+mix 40 100+close"}, sdl=True, status=1),
    # A run of a fixed length (--frames) is for tests: the game plays its own mix.
    Case("mix-frames", ["--frames", "30"], game="menu=4:open+set audio.effects=100+close",
         settings="[audio]\neffects = 30\n", sdl=True, status=0, mix="silent"),
    Case("mix-frames-n64", ["--frames", "30", "--renderer", "software"], settings="[audio]\nmusic = 0\n",
         env={"FAKEPRESENTER_MENU": "open+mix 40 100 7+close"}, sdl=True, status=0, mix="silent"),
    Case("mix-record", ["--record", "rec", "--stop-after-pads", "30"], script=MOVING, game="frames=1000",
         settings="[audio]\nmusic = 0\n", sdl=True, status=0, mix="silent"),
    Case("mix-replay", ["--replay", "rec"], game="frames=1000,menu=4:open+set audio.music=40+close",
         settings="[audio]\nmusic = 0\n", source=("mix-record", "rec"), sdl=True, status=0, mix="silent"),
    Case("mix-recover", ["--recover", "part", "--out", "out"], game="frames=1000,menu=4:open+set audio.music=40+close",
         settings="[audio]\nmusic = 0\n", source=("mix-record", "part"), prepare=truncate_journal, sdl=True,
         status=0, mix="silent"),
]


def copy_package(repo, work, launcher, presenter, game):
    py, native, tools = work / "py-package", work / "native-package", work / "bin"
    for folder in (py, native, tools):
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True)
    for name, source in PYTHON_FILES.items():
        copy(repo / source, py / name)
    text = (py / "live_movie.py").read_text(encoding="utf-8")
    if text.count(SDL_LINE) != 1:
        sys.exit("compare_play: the SDL line of live_movie.py changed")
    (py / "live_movie.py").write_text(text.replace(SDL_LINE, SCRIPTED), encoding="utf-8")
    text = (py / "oschannel.py").read_text(encoding="utf-8")
    if text.count(MESSAGE_LINE) != 1:
        sys.exit("compare_play: show_message of oschannel.py changed")
    (py / "oschannel.py").write_text(text.replace(MESSAGE_LINE, MESSAGE_SPY), encoding="utf-8")
    text = (py / "native_movie.py").read_text(encoding="utf-8")
    if text.count(JOURNAL_LINE) != 1:
        sys.exit("compare_play: the journal's open line of native_movie.py changed")
    (py / "native_movie.py").write_text(text.replace(JOURNAL_LINE, SLOW_JOURNAL), encoding="utf-8")
    # The sound helper of the reference is a Python program. On a busy computer it does not start and end within 2 s,
    # and the line about that is only on one side then.
    text = (py / "play").read_text(encoding="utf-8")
    if text.count(HELPER_LINE) != 1:
        sys.exit("compare_play: the wait for the sound helper in play changed")
    (py / "play").write_text(text.replace(HELPER_LINE, HELPER_LINE.replace("2", "60")), encoding="utf-8")
    copy(Path(__file__).with_name("test_sdl.py"), py / "test_sdl.py")
    exe = EXE
    copy(launcher, native / ("sloprano64" + exe))
    python = [sys.executable]
    if WINDOWS:
        # The package's own form: the embeddable Python in the folder of play (its ._pth file names that folder).
        for item in Path(sys.executable).parent.iterdir():
            if item.is_file():
                copy(item, py / item.name)
        python = [str(py / "python.exe"), "-X", "utf8"]
    for folder in (py, native):
        (folder / "version.txt").write_text("compare_play\n", encoding="utf-8")
        copy(presenter, folder / ("presenter" + exe))
    for name in ("fakegame-play", "fakegame-n64"):
        copy(game, tools / (name + exe))
    if not WINDOWS:
        zenity = tools / "zenity"
        zenity.write_text("#!/bin/sh\nexit 1\n", encoding="utf-8")
        zenity.chmod(0o755)
    return {"python": python + ["-B", str(py / "play")],
            "native": [str(native / ("sloprano64" + exe)), "--play-role"]}, tools


# Linux: the cases whose recording holds the fake game's long wait (long_wait). Each launcher must log it: without this
# list a loss on both sides would look equal. A new recording that the fake game ends in this way belongs here too.
WAITS = {"interrupt-ordinary", "interrupt-record", "interrupt-record-ignored", "invert-automatic-replay",
         "invert-live-ordinary", "invert-ordinary", "menu-held", "menu-settings", "menu-shoulders", "mix-ordinary",
         "ordinary-blank-save", "ordinary-controller", "ordinary-moving", "ordinary-moving-set", "ordinary-sound",
         "record-n64", "record-window", "replay-device", "replay-device-differs"}


def long_wait(stalls):
    """Whether a stalls.log holds the wait of 500 ms that the fake game makes on purpose (at an interrupt and after it
    closed the pictures). Each launcher must record that one. On a loaded machine the launcher can begin its wait up to
    200 ms after the game did, so 300 ms are enough here. A shorter wait or a page fault comes from the load of the
    machine, so a launcher can have it on one side only."""
    waits = re.findall(rb"^stall .*\bms=([0-9.]+) .*\bcall=game-state-wait\b", stalls, re.M)
    return any(float(ms) >= 300 for ms in waits)


def collect(root):
    """Every file that play may have written, by relative path. The test's own files are left out."""
    files = {}
    own = {"children.log", "children.log.wait", "children.log.sent", "script.txt", "messages.txt", "stderr.txt"}
    for path in sorted(root.rglob("*")):
        relative = path.relative_to(root).as_posix()
        if relative.split("/")[0] in ("home", "state", "cache", "runtime", "local", "temp") or relative in own or \
                path.is_dir():
            continue
        name = STAMP.sub("STAMP", relative)
        data = path.read_bytes()
        if path.name == "stalls.log":
            if not long_wait(data):
                continue
            data = b"(times)"
        files[name] = data
    return files


def run_side(case, side, command, tools, work, rom, results):
    root = work / case.name / side
    shutil.rmtree(root, ignore_errors=True)
    for name in ("home", "config", "data", "state", "cache", "runtime", "sessions", "local", "temp"):
        (root / name).mkdir(parents=True)
    (root / "runtime").chmod(0o700)
    # Linux: the settings in XDG_CONFIG_HOME and the save in XDG_DATA_HOME. Windows: both in APPDATA.
    settings_home, save_home = (root / "config", root / "config") if WINDOWS else (root / "config", root / "data")
    if case.settings is not None:
        (settings_home / "sloprano64").mkdir(exist_ok=True)
        (settings_home / "sloprano64/settings.ini").write_text(case.settings, encoding="utf-8")
    if case.save is not None:
        (save_home / "sloprano64").mkdir(exist_ok=True)
        (save_home / "sloprano64/sloprano64-us.eep").write_bytes(case.save)
    if case.source:
        source_case, target, *where = case.source
        # Both sides start from the session that Python recorded: its folder rec, or the one folder that matches
        # where (the dated session of ordinary play).
        found = sorted((work / source_case / "python").glob(where[0] if where else "rec"))
        if len(found) != 1:
            raise RuntimeError(f"{case.name}: {len(found)} source folders in {source_case}, not 1")
        shutil.copytree(found[0], root / target, copy_function=copy)
    if case.prepare:
        case.prepare(root)
    if WINDOWS:
        system = {name: os.environ[name] for name in ("SystemRoot", "windir", "ComSpec", "PATHEXT")
                  if name in os.environ}
        env = dict(system, PATH=os.pathsep.join([str(tools), os.path.join(system.get("SystemRoot", "C:\\windows"),
                                                                           "system32")]),
                   APPDATA=str(root / "config"), LOCALAPPDATA=str(root / "local"), USERPROFILE=str(root / "home"),
                   TEMP=str(root / "temp"), TMP=str(root / "temp"))
    else:
        env = {"PATH": f"{tools}:/usr/bin:/bin", "HOME": str(root / "home"), "LC_ALL": "C.UTF-8",
               "XDG_CONFIG_HOME": str(root / "config"), "XDG_DATA_HOME": str(root / "data"),
               "XDG_STATE_HOME": str(root / "state"), "XDG_CACHE_HOME": str(root / "cache"),
               "XDG_RUNTIME_DIR": str(root / "runtime")}
    if case.home:
        env["USERPROFILE" if WINDOWS else "HOME"] = str(root)
    env.update({
        "CONKER_SESSIONS": str(root / "sessions"),
        "CONKER_PLAY": str(tools / ("fakegame-play" + EXE)), "CONKER_NATIVE": str(tools / ("fakegame-n64" + EXE)),
        "CONKER_ROM": str(rom), "FAKEGAME": case.game.replace("{save}", str(save_home / "sloprano64")),
        "FAKEGAME_LOG": str(root / "children.log"),
        "SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "PYTHONDONTWRITEBYTECODE": "1",
    })
    env.update({name: value.replace("{root}", str(root)) for name, value in case.env.items()})
    # Always a script, also an empty one: no side may see a real controller of this machine.
    # The message windows go into messages.txt on both sides (test_sdl.show_message).
    (root / "script.txt").write_text((case.script or "") + f"messages {root / 'messages.txt'}\n", encoding="utf-8")
    env["SLOPRANO64_TEST"] = str(root / "script.txt")
    # bwrap, where the machine has it: an empty /dev/input, so that not even SDL's scan sees a real controller.
    jail = ["bwrap", "--die-with-parent", "--dev-bind", "/", "/", "--tmpfs", "/dev/input", "--"] \
        if not WINDOWS and shutil.which("bwrap") else []
    if case.rom_fifo:
        run = ctrl_c_in_rom_check(command + case.args, root, env, rom)
    else:
        ignore = (lambda: signal.signal(signal.SIGINT, signal.SIG_IGN)) if case.sigint_ignored else None
        run = subprocess.run(jail + command + case.args, cwd=root, env=env, stdin=subprocess.DEVNULL,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=300, preexec_fn=ignore)
    (root / "stderr.txt").write_bytes(run.stderr)
    text = run.stderr.decode("utf-8", "replace")
    # repr() of a Windows path doubles its backslashes, as in the file name of an OSError.
    text = text.replace(str(root).replace("\\", "\\\\"), "ROOT")
    text = text.replace(str(root), "ROOT").replace(str(work), "WORK").replace(str(rom), "ROM")
    text = STAMP.sub("STAMP", text)
    lines = text.splitlines()
    if run.returncode == 2:
        # argparse's usage line is not the same: compare the error line, without the program's name.
        lines = [re.sub(r"^\S+: error:", "error:", line) for line in lines if not line.startswith(("usage:", " "))]
    def normal(text):
        text = text.replace(str(root), "ROOT").replace(str(work), "WORK").replace(str(rom), "ROM")
        return STAMP.sub("STAMP", text)
    messages = (root / "messages.txt").read_text(encoding="utf-8") if (root / "messages.txt").exists() else ""
    children = (root / "children.log").read_text(encoding="utf-8") if (root / "children.log").exists() else ""
    # The native launcher asks the game which cameras turn. Python play does not, and swaps C left and C right always.
    children = children.replace(" PORT_LIVE_CAMERA_TURNS=1", "")
    children = STAMP.sub("STAMP", children.replace(str(root), "ROOT").replace(str(work), "WORK").replace(str(rom), "ROM"))
    if case.presenter_race:
        children = "\n".join(line for line in children.splitlines() if not line.startswith("presenter "))
    results[(case.name, side)] = root
    mix_log = root / "children.log.mix"
    mix = dict(channel=sum("PORT_LIVE_MIX_FD=" in line for line in children.splitlines()),
               log=mix_log.read_text(encoding="utf-8") if mix_log.exists() else None)
    # Sorted: the presenter and the game start at the same time, so their lines come in either order.
    return dict(status=run.returncode, stderr=lines, children=sorted(children.splitlines()), files=collect(root),
                messages=normal(messages).split("\n\f\n"), mix=mix)


def pad_words(root):
    """Port 1's word of each read. A line of the fake game's log has the words of one read: one, or four with a boot
    mask (version 7). The cases have no controller on ports 2 to 4."""
    path = root / "children.log.pad"
    lines = [line.split() for line in path.read_text().splitlines() if line.split()] if path.exists() else []
    return [int(words[0], 16) for words in lines]


def swap_c(word):
    """The camera inversion of a pad word: C right (0x00010000) and C left (0x00020000) change places."""
    if word == 0xFFFFFFFF:
        return word
    return word & ~0x30000 | (word & 0x10000) << 1 | (word & 0x20000) >> 1


def check_pads(case, results):
    """The words of case against those of case.pads[0], on both sides."""
    other, how = case.pads
    problems = []
    for side in SIDES:
        mine, theirs = pad_words(results[(case.name, side)]), pad_words(results[(other, side)])
        if not any(word != 0xFFFFFFFF and word & 0x30000 for word in theirs):
            problems.append(f"{side}: {other} sends no C left or C right, so the case tests nothing")
        if how.startswith("swapped from "):
            # The menu message comes before this pad (menu=N), and the swap starts with that pad's word.
            later = int(how.split()[-1])
            edges = theirs[later - 1:later + 1]
            if len(edges) < 2 or not all(word != 0xFFFFFFFF and word & 0x30000 for word in edges):
                problems.append(f"{side}: words {later - 1} and {later} of {other} need C left or C right, so that a "
                                f"swap one word early or late fails: {[hex(w) for w in theirs[:later + 4]]}")
            moves = [any(w != 0xFFFFFFFF and w & 0x30000 for w in part) for part in (theirs[:later], theirs[later:])]
            if not all(moves):
                problems.append(f"{side}: the change at word {later} leaves no C left or C right on one side")
            expected = theirs[:later] + [swap_c(word) for word in theirs[later:]]
        else:
            expected = [swap_c(word) for word in theirs] if how == "swapped" else theirs
        if mine != expected:
            first = next((i for i, (a, b) in enumerate(zip(mine, expected)) if a != b), min(len(mine), len(expected)))
            problems.append(f"{side}: the game's words are not those of {other} ({how}): first difference at word "
                            f"{first}, {len(mine)} and {len(expected)} words")
    return problems


def compare(case, python, native):
    problems = []
    if python["status"] != native["status"]:
        problems.append(f"status: python {python['status']}, native {native['status']}")
    if case.status is not None and python["status"] != case.status:
        problems.append(f"python status {python['status']}, the case expects {case.status}:\n" +
                        "\n".join(python["stderr"][-6:]))
    failed_mkdir = [sum(line.startswith("mkdir failed: ") for line in side["children"]) for side in (python, native)]
    if case.mkdir_fails and failed_mkdir != [1, 1]:
        problems.append(f"the fake game's mkdir= must fail once on each side: the counts are {failed_mkdir}")
    elif not case.mkdir_fails and any(failed_mkdir):
        problems.append("the fake game could not make the folder of mkdir=, so the case tests nothing")
    for side, output in (("python", python), ("native", native)):
        problems += [f"{side}: {line}" for line in output["children"] if " log is not complete after " in line]
        # The fake game opens this log before its first answer, so each game with a controller channel has it, also a
        # game that the launcher ends before the first word. A log that is missing on both sides would look equal.
        if any(" PORT_LIVE_PAD_FD=" in line for line in output["children"]) and "children.log.pad" not in output["files"]:
            problems.append(f"{side}: the fake game has a controller channel but no children.log.pad")
    for key in ("stderr", "children", "messages"):
        if python[key] != native[key]:
            diff = difflib.unified_diff(python[key], native[key], "python", "native", lineterm="", n=1)
            problems.append(f"{key} differs:\n" + "\n".join(list(diff)[:40]))
    for side, output in (("python", python), ("native", native)):
        got = output["mix"]
        if case.mix == "silent" and (got["channel"] or got["log"] is not None):
            problems.append(f"{side}: the volume channel must stay closed here: {got['channel']} children got "
                            f"PORT_LIVE_MIX_FD, messages {got['log']!r}")
        elif case.mix not in (None, "silent") and (got["channel"] != 1 or (got["log"] or "") != case.mix):
            problems.append(f"{side}: the volume channel: {got['channel']} children got PORT_LIVE_MIX_FD, messages "
                            f"{got['log']!r}, the case expects one child and {case.mix!r}")
        if case.name in WAITS and not WINDOWS and not any(name.endswith("stalls.log") for name in output["files"]):
            problems.append(f"{side}: no stalls.log with the long wait of the fake game")
    names = sorted(set(python["files"]) | set(native["files"]))
    for name in names:
        a, b = python["files"].get(name), native["files"].get(name)
        if a != b:
            what = "missing in native" if b is None else "missing in python" if a is None else \
                f"differs ({len(a)} and {len(b)} bytes)"
            problems.append(f"file {name}: {what}")
    return problems


# The groups that take much longer than the others (parts.py): Python play waits 10 s for a game that hangs.
SECONDS = {"record-old-game": 11, "free-window-error": 13, "window-window-error": 13, "saveloss-error": 13,
           "record-off-stop": 13}


def groups():
    """The cases by the first case that they need (source, pads): {first case: [names]}."""
    by_name, found = {case.name: case for case in CASES}, {}
    for case in CASES:
        first = case
        while first.source or first.pads:
            first = by_name[(first.source or first.pads)[0]]
        found.setdefault(first.name, []).append(case.name)
    return found


def main():
    if not WINDOWS:
        # A shell that starts this in the background without job control ignores SIGINT, and the children inherit
        # that. Python play then keeps ignoring Ctrl+C where it has no handler of its own, and the native launcher
        # does not. A handled signal is the default again in each child.
        signal.signal(signal.SIGINT, signal.default_int_handler)
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--launcher", type=Path, required=True)
    p.add_argument("--game", type=Path, required=True)
    p.add_argument("--presenter", type=Path, required=True)
    p.add_argument("--repo", type=Path, required=True)
    p.add_argument("--work", type=Path, required=True)
    p.add_argument("--rom", type=Path, default=os.environ.get("CONKER_TEST_ROM"))
    p.add_argument("--sdl", action="store_true", help="also the cases with sound (SDL on both sides)")
    p.add_argument("--wine", action="store_true")
    p.add_argument("--case", action="append", help="run only this case (and the cases that it needs)")
    p.add_argument("--part", type=parts.part, help="K/N: run the cases of part K of N (parts.py)")
    args = p.parse_args()
    if args.wine:
        print("compare_play: the Windows comparison runs with the embeddable Windows Python under Wine: build with "
              "-DPORT_WIN_PYTHON=PATH_OF_python.exe. Not run here.")
        return 77
    repo = args.repo.resolve()
    rom = (args.rom or repo / "baserom.us.z64").resolve()
    if not rom.is_file():
        print(f"compare_play: no ROM at {rom}; skipped")
        return 77
    work = args.work.resolve()
    commands, tools = copy_package(repo, work, args.launcher.resolve(), args.presenter.resolve(), args.game.resolve())
    wanted = set(args.case or [])
    if args.part:
        found = groups()
        names = parts.chosen({name: SECONDS.get(name, 1.5 * len(found[name])) for name in found}, args.part)
        wanted = {case for name in names for case in found[name]}
    for case in reversed(CASES):  # a case comes after the cases that it needs
        if wanted and case.name in wanted and case.source:
            wanted.add(case.source[0])
        if wanted and case.name in wanted and case.pads:
            wanted.add(case.pads[0])
    results, failed, run = {}, [], 0
    for case in CASES:
        if (wanted and case.name not in wanted) or (case.sdl and not args.sdl) or (case.posix and WINDOWS):
            continue
        if case.nonroot and hasattr(os, "geteuid") and os.geteuid() == 0:
            print(f"skip {case.name}: root can write a read-only file")
            continue
        outputs = {side: run_side(case, side, commands[side], tools, work, rom, results) for side in SIDES}
        problems = compare(case, outputs["python"], outputs["native"])
        if case.pads:
            problems += check_pads(case, results)
        run += 1
        if problems:
            failed.append(case.name)
            print(f"FAIL {case.name}:\n  " + "\n  ".join("\n  ".join(problem.splitlines()) for problem in problems))
        else:
            count = len(outputs["python"]["files"])
            print(f"ok   {case.name}: status {outputs['python']['status']}, {len(outputs['python']['stderr'])} "
                  f"lines, {len(outputs['python']['children'])} starts, {count} files")
    print(f"compare_play: {run - len(failed)} of {run} cases equal")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
