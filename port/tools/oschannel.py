"""Process and channel conventions for tools/play. *_FD holds a decimal fd or Win32 HANDLE."""
from contextlib import ExitStack, contextmanager
import argparse
import ctypes
from functools import cache
import io
import os
from pathlib import Path
import re
import select
import shlex
import signal
import socket
import subprocess
import sys
import time

WINDOWS = os.name == "nt"
if WINDOWS:
    import _winapi as win
    import msvcrt
else:
    import fcntl

# ctypes needs the full path: on Windows a bare name does not search the launcher's folder.
SDL2 = str(Path(__file__).with_name("SDL2.dll")) if WINDOWS else "libSDL2-2.0.so.0"
# The presenter's controller hints (port/front/presenter.cpp). SDL2.dll is built without HIDAPI, so the launcher
# also reads Xbox-compatible controllers through XInput only.
XINPUT_ONLY = {"SDL_DIRECTINPUT_ENABLED": "0", "SDL_JOYSTICK_WGI": "0", "SDL_JOYSTICK_RAWINPUT": "0"}


def packaged(launcher):
    """True if play runs from a package: the Windows package, or a Linux package with version.txt beside play."""
    return WINDOWS or (launcher / "version.txt").is_file()


def program(launcher, relative):
    """A package puts the programs and Python modules next to play. A checkout keeps them in its build folders."""
    if WINDOWS:
        name = launcher / Path(relative).name
        return name if name.suffix else name.with_suffix(".exe")
    if packaged(launcher):
        return launcher / Path(relative).name
    return launcher.parent / relative


def software_fallback(launcher, presenter, choice):
    if packaged(launcher):  # A package has no Python presenter.
        raise ValueError(f"C++ presenter missing at {presenter}")
    if choice == "cpp":
        raise ValueError(f"C++ presenter missing at {presenter}. Build it with port/front/build.sh")
    return [sys.executable, launcher / "live_video.py"]


def missing_game(native):
    message = f"Native game missing at {native}"
    return message if packaged(Path(native).parent) else message + ". Build the conker target in port/build/dev"


def missing_helper(gpu):
    message = f"RT64 helper missing at {gpu}"
    return message if packaged(Path(gpu).parent) else message + ". Build it with port/rt64/build.sh"


def missing_rt64(play):
    message = f"RT64 game missing at {play}"
    return message if packaged(Path(play).parent) else message + ". Build it with port/rt64/build.sh"


def menu_help():
    common = ("F11 or Alt+Enter toggles fullscreen. For the menu, use --renderer software --presenter cpp "
              "--no-record. Escape or Back pauses free play, replay or recovery. Escape ends a recording.")
    return common + " RT64 has no menu yet. Escape quits there." if WINDOWS else common + (
        " RT64 (in process or with --pipe) and Python have no menu yet. Escape quits there.")


def session_help(launcher):
    if WINDOWS:
        return r"%%LOCALAPPDATA%%\Sloprano64\play-sessions"
    return "~/.local/share/sloprano64/play-sessions" if packaged(launcher) else "port/build/play-sessions"


def save_help():
    if WINDOWS:
        return r"%%APPDATA%%\sloprano64\sloprano64-us.eep"
    folder = "~/Library/Application Support" if sys.platform == "darwin" else "~/.local/share"
    return folder + "/sloprano64/sloprano64-us.eep"


def sessions(launcher):
    """The folder of recorded sessions. CONKER_SESSIONS chooses another one. A checkout keeps its own, so that runs
    from a checkout never write into the player's data folder."""
    if os.environ.get("CONKER_SESSIONS"):
        return Path(os.environ["CONKER_SESSIONS"])
    if WINDOWS:
        return _local_app_data("record a session") / "Sloprano64/play-sessions"
    if packaged(launcher):
        return _xdg("XDG_DATA_HOME", ".local/share") / "sloprano64/play-sessions"
    return launcher.parent / "build/play-sessions"


def logs():
    """The folder of the start script's logs."""
    if WINDOWS:
        return _local_app_data("keep a log") / "Sloprano64/logs"
    return _xdg("XDG_STATE_HOME", ".local/state") / "sloprano64/logs"


def _local_app_data(purpose):
    base = Path(os.environ.get("LOCALAPPDATA", ""))
    if not base.is_absolute():
        raise ValueError(f"Set LOCALAPPDATA to an absolute path to {purpose}")
    return base


def _xdg(name, default):
    """A folder of the XDG rules. They ignore a relative path."""
    base = Path(os.environ.get(name, ""))
    return base if base.is_absolute() else Path.home() / default


def player_save():
    """The player's save. Windows keeps it beside the settings, so it can follow the profile to another computer."""
    if WINDOWS:
        base = Path(os.environ.get("APPDATA", ""))
        if not base.is_absolute():
            raise ValueError("Set APPDATA to an absolute path, or choose a save with --save FILE")
    elif sys.platform == "darwin":
        base = Path.home() / "Library/Application Support"
    else:
        base = _xdg("XDG_DATA_HOME", ".local/share")
    return base / "sloprano64/sloprano64-us.eep"


def lock(file):
    """Take the lock of an open file until it closes. False means that another process has it."""
    try:
        if WINDOWS:
            msvcrt.locking(file.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            fcntl.flock(file, fcntl.LOCK_EX | fcntl.LOCK_NB)
        return True
    except (BlockingIOError, PermissionError):
        return False


def replace(source, target):
    """Rename source over target and make the new name survive a power loss."""
    if WINDOWS:
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        if not kernel.MoveFileExW(str(source), str(target), 1 | 8):  # REPLACE_EXISTING, WRITE_THROUGH
            raise ctypes.WinError(ctypes.get_last_error())
        return
    os.replace(source, target)
    flush_folder(target.parent)


def flush_folder(path):
    """Make new names in a folder survive a power loss. The files are in place already, so an error is no failure: some
    file systems cannot do this, and Windows has no such call."""
    try:
        folder = os.open(path, os.O_RDONLY)
        try:
            os.fsync(folder)
        finally:
            os.close(folder)
    except OSError:
        pass


def frame_rate(text):
    """The value of --frame-rate: frames per second from 31 to 1000, or "display"."""
    if text == "display":
        return text
    if re.fullmatch(r"[0-9]{2,4}", text) and 31 <= int(text) <= 1000:
        return int(text)
    raise argparse.ArgumentTypeError("use a rate from 31 to 1000 or display")


def render_options(parser, play):
    if WINDOWS:
        parser.set_defaults(pipe=False, rdp_words=False)
        # A package without the RT64 game plays in N64 mode, with no message about RT64.
        parser.add_argument("--renderer", choices=("software", "rt64"), default=None if play.is_file() else "software",
                            help="play renderer (default: rt64 if this package has it, or the saved choice in free play)")
        parser.add_argument("--presenter", choices=("auto", "cpp"), default="auto")
    else:
        parser.add_argument("--renderer", choices=("software", "rt64"),
                            help="play renderer (default: rt64, or the saved choice in free play)")
        parser.add_argument("--pipe", action="store_true", help="run RT64 in the separate control process")
        parser.add_argument("--rdp-words", action="store_true",
                            help="send raw RDP commands to RT64 instead of display lists")
        parser.add_argument("--presenter", choices=("auto", "cpp", "python"), default="auto",
                            help="software presenter (default: C++ if built, otherwise Python)")
    # The Original preset is this start option: the menu never switches the renderer.
    parser.add_argument("--original", action="store_const", dest="renderer", const="software",
                        default=argparse.SUPPRESS, help="the Original preset: N64 mode, as --renderer software. Checked frame by frame against the "
                             "original game running on a reference emulator.")
    parser.add_argument("--interpolation", action=argparse.BooleanOptionalAction,
                        help="draw pictures between the game's pictures (RT64 only, default: the saved choice, which "
                             "starts on)")
    parser.add_argument("--frame-rate", type=frame_rate, metavar="N|display",
                        help="pictures per second with interpolation, 31 to 1000, or display for every refresh (RT64 "
                             "only, default: the saved choice, which starts at 60; the game uses the nearest rate that "
                             "divides the refresh of the display)")
    parser.add_argument("--widescreen", action=argparse.BooleanOptionalAction,
                        help="widen the view up to 16:9, which changes the game (RT64 only, default: the saved "
                             "choice, a replay keeps the recorded view)")


def prepare_environment():
    if sys.platform == "linux":
        # Play uses local files. Avoid waiting for desktop GVFS services.
        os.environ.setdefault("GIO_USE_VFS", "local")
    os.environ.setdefault("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1")
    if WINDOWS:
        for name, value in XINPUT_ONLY.items():
            os.environ.setdefault(name, value)


@cache
def _launcher_job():
    # Join before creating even the settings child. Each child then joins at
    # creation, with no gap in which a launcher crash can leave it running.
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    handle = ctypes.c_void_p
    kernel.CreateJobObjectW.restype = handle
    kernel.SetInformationJobObject.argtypes = [handle, ctypes.c_int, handle, ctypes.c_uint32]
    kernel.AssignProcessToJobObject.argtypes = [handle, handle]
    job = kernel.CreateJobObjectW(None, None)
    if not job:
        raise ctypes.WinError(ctypes.get_last_error())
    # Win64 JOBOBJECT_EXTENDED_LIMIT_INFORMATION (class 9). LimitFlags follows
    # two LARGE_INTEGERs. Leave the rest of the 144-byte structure zeroed.
    limits = (ctypes.c_uint32 * 36)()
    limits[4] = 0x2000  # JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
    if not (kernel.SetInformationJobObject(job, 9, limits, ctypes.sizeof(limits)) and
            kernel.AssignProcessToJobObject(job, win.GetCurrentProcess())):
        error = ctypes.WinError(ctypes.get_last_error())
        win.CloseHandle(job)
        raise error
    # The launcher owns the only handle. The OS closes it at process exit.
    return job


def group(recording=False):
    if WINDOWS:
        _launcher_job()
        return dict(creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
    return dict(process_group=0) if recording else {}


def number(channel):
    fd = channel.fileno()
    return msvcrt.get_osfhandle(fd) if WINDOWS else fd


@contextmanager
def inherit(handles):
    """Temporarily allow just the listed channels. Popen adds its own standard streams."""
    if not WINDOWS:
        yield dict(pass_fds=handles)
        return
    info = subprocess.STARTUPINFO(lpAttributeList={"handle_list": list(handles)})
    with ExitStack() as restore:
        for handle in handles:
            if not os.get_handle_inheritable(handle):
                os.set_handle_inheritable(handle, True)
                restore.callback(os.set_handle_inheritable, handle, False)
        yield dict(close_fds=True, startupinfo=info)


class _Pipe(io.FileIO):
    """Synchronous pipe. FileIO also gives Popen a CRT descriptor for stdin."""
    timeout = None

    def __init__(self, handle, messages, fd=None):
        self.mode_bits = win.PIPE_READMODE_MESSAGE if messages else 0
        if fd is None:
            try:
                fd = msvcrt.open_osfhandle(handle, os.O_BINARY | os.O_RDWR)
            except BaseException:
                win.CloseHandle(handle)
                raise
        super().__init__(fd, "r+b")

    def setblocking(self, blocking):
        mode = self.mode_bits | (0 if blocking else 1)  # PIPE_NOWAIT
        win.SetNamedPipeHandleState(number(self), mode, None, None)
        self.timeout = None if blocking else 0

    def settimeout(self, seconds):
        self.timeout = seconds

    def recv(self, size):
        if self.timeout is not None and not readable(self, self.timeout):
            raise TimeoutError if self.timeout else BlockingIOError  # as a socket
        try:
            data, status = win.ReadFile(number(self), size)
        except BrokenPipeError:
            return b""
        if status:
            raise ctypes.WinError(status)  # including oversized messages
        return data

    def sendall(self, message):
        count, status = win.WriteFile(number(self), message)
        if status:
            raise ctypes.WinError(status)
        if count != len(message):
            raise BlockingIOError("short pipe write")


def child_end(value, messages=True):
    """A child's end of a launcher channel: 0 for stdin, or the number of a *_FD variable."""
    if not WINDOWS:
        return socket.socket(fileno=value)
    # Wrap stdin's own descriptor: a second one for its handle would close the handle twice.
    return _Pipe(None, messages, fd=0) if value == 0 else _Pipe(value, messages)


def readable(channel, timeout):
    if not WINDOWS:
        return bool(select.select([channel], [], [], timeout)[0])
    end = time.monotonic() + timeout
    while True:
        try:
            if win.PeekNamedPipe(number(channel))[0]:
                return True
        except BrokenPipeError:
            return True  # recv returns EOF
        left = end - time.monotonic()
        if left <= 0:
            return False
        time.sleep(min(.001, left))


def _pipes(messages=False, size=65536):
    name = rf"\\.\pipe\sloprano64-{os.urandom(16).hex()}"
    access = win.PIPE_ACCESS_DUPLEX | win.FILE_FLAG_FIRST_PIPE_INSTANCE
    mode = win.PIPE_TYPE_MESSAGE | win.PIPE_READMODE_MESSAGE if messages else 0
    server = win.CreateNamedPipe(name, access, mode | 8, 1, size, size, 0, 0)  # PIPE_REJECT_REMOTE_CLIENTS
    with ExitStack() as cleanup:
        a = cleanup.enter_context(_Pipe(server, messages))
        client = win.CreateFile(name, win.GENERIC_READ | win.GENERIC_WRITE, 0, 0, win.OPEN_EXISTING, 0, 0)
        b = cleanup.enter_context(_Pipe(client, messages))
        if messages:
            b.setblocking(True)  # The client starts in byte read mode.
        cleanup.pop_all()
        return a, b


# The rate word and the largest AI DMA (src/platform/host_win32.c). The game writes each message without waiting, all or
# nothing, so a Windows pipe smaller than this would drop the message every time.
AUDIO_MESSAGE = 4 + 0x40000


@contextmanager
def socket_pair(kind=socket.SOCK_STREAM, *, messages=False, audio=False):
    if WINDOWS:
        a, b = _pipes(messages or audio, AUDIO_MESSAGE if audio else 65536)
    else:
        a, b = socket.socketpair(type=socket.SOCK_SEQPACKET if messages or audio else kind)
    with a, b:
        if audio and not WINDOWS:
            b.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 16384)
        yield a, b


def video_pipe(movie):
    if WINDOWS:
        return _pipes(size=1 << 20)
    if movie:
        reader, writer = os.pipe()
        return os.fdopen(reader, "rb"), os.fdopen(writer, "wb")
    return subprocess.PIPE, None


@contextmanager
def sealed_image(seed):
    with os.fdopen(os.memfd_create("conker-start-eeprom", os.MFD_ALLOW_SEALING), "wb") as image:
        image.write(seed)
        image.flush()
        fcntl.fcntl(image, fcntl.F_ADD_SEALS, fcntl.F_SEAL_WRITE | fcntl.F_SEAL_SHRINK |
                    fcntl.F_SEAL_GROW | fcntl.F_SEAL_SEAL)
        yield image.fileno()


def starting_image(directory, seed, handles, startup, session):
    if not WINDOWS:
        fd = startup.enter_context(sealed_image(seed))
        handles.append(fd)
        return f"/proc/self/fd/{fd}"
    path = (directory / "start.eep").resolve(strict=True)
    # FILE_SHARE_READ denies writes and replacement until the game exits.
    lock = win.CreateFile(str(path), win.GENERIC_READ, 1, 0, win.OPEN_EXISTING, 0, 0)
    session.callback(win.CloseHandle, lock)
    if path.read_bytes() != seed:
        raise ValueError("start.eep differs from the native movie")
    return str(path)


def quit_channel(stack, env, handles):
    if WINDOWS:
        sender, receiver = stack.enter_context(socket_pair())
        handles.append(number(receiver))
        env["PORT_LIVE_QUIT_FD"] = str(number(receiver))
        return sender


def stop(child, quit_pipe=None):
    """End a child. False if it still exists after a kill, for example because it hangs in a driver."""
    if child is None or child.poll() is not None:
        return True
    try:
        if quit_pipe is None:
            child.terminate()
        else:
            try:
                quit_pipe.sendall(b"quit")
            except BrokenPipeError:
                pass
        child.wait(5)
    except BaseException as error:  # Ctrl+C too: the child must not outlive the launcher.
        child.kill()
        ended = True
        try:
            child.wait(5)
        except subprocess.TimeoutExpired:
            ended = False
        if not isinstance(error, subprocess.TimeoutExpired):
            raise
        return ended
    return True


def quoted(path):
    """The path as one word of a command line."""
    return subprocess.list2cmdline([str(path)]) if WINDOWS else shlex.quote(str(path))


def show_message(text):
    """Show text in a window with one button, and wait for that button. False if SDL cannot show it."""
    try:
        show = ctypes.CDLL(SDL2).SDL_ShowSimpleMessageBox
    except (OSError, AttributeError):
        return False
    show.argtypes, show.restype = [ctypes.c_uint32, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p], ctypes.c_int
    return show(0x20, b"Sloprano 64", text.encode(errors="replace"), None) == 0  # SDL_MESSAGEBOX_WARNING


def game_status(status, window_closed):
    if not WINDOWS and window_closed and status == -signal.SIGTERM:
        return 0
    return status


def successful(status):
    return status == 0 or (not WINDOWS and status == -signal.SIGPIPE)
