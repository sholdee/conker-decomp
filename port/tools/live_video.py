"""Present native VI-selected RGBA5551 fields onto an SDL window surface."""
import ctypes as C
import fcntl
import os
from pathlib import Path
import select
import struct
import sys
import threading
import zlib

HEADER = struct.Struct("<5I")
# The game writes each field (126,144 bytes, 123 KiB, at 292 x 216) with blocking writes, and a Linux pipe holds 64 KiB by default.
# Room for several fields lets the game go on while the reader thread waits for a CPU. An unprivileged process may
# raise a pipe to /proc/sys/fs/pipe-max-size, 1 MiB by default.
PIPE_BYTES = 1 << 20
# The program's icon (port/package/icon/README.md). The window takes its 128 x 128 image, as
# port/front/window_icon.h gives it to the C++ presenter.
ICON = Path(__file__).resolve().parents[1] / "package/icon/Sloprano64.ico"


def icon_image(ico, side):
    """The pixels of the side x side image of an .ico whose images are 32-bit bitmaps with alpha (the file
    in port/package/icon), top row first, in the bytes blue, green, red and alpha, or None. A bitmap starts at its
    bottom row."""
    row = 4 * side
    count = struct.unpack_from("<H", ico, 4)[0] if len(ico) >= 6 else 0
    for entry in range(6, min(6 + 16 * count, len(ico) - 15), 16):
        size, at = struct.unpack_from("<II", ico, entry + 8)
        if (ico[entry] or 256) != side or size < 40 + row * side or at + size > len(ico):
            continue
        if struct.unpack_from("<IiiHHI", ico, at) != (40, side, 2 * side, 1, 32, 0):
            continue
        bits = at + 40
        return b"".join(ico[bits + row * (side - 1 - y):bits + row * (side - y)] for y in range(side))
    return None


def set_window_icon(sdl, window):
    """Give the window the program's icon. Without the file (a copy of this tool alone), the window has none."""
    try:
        pixels = icon_image(ICON.read_bytes(), 128)
    except OSError:
        return
    if pixels is None:
        return
    buffer = C.create_string_buffer(pixels, len(pixels))
    # Blue, green, red and alpha bytes are these masks of a little-endian 32-bit pixel. SDL copies the image.
    surface = sdl.SDL_CreateRGBSurfaceFrom(buffer, 128, 128, 32, 512, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000)
    if surface:
        sdl.SDL_SetWindowIcon(window, surface)
        sdl.SDL_FreeSurface(surface)


class Rect(C.Structure):
    _fields_ = [(name, C.c_int) for name in ("x", "y", "w", "h")]


class Surface(C.Structure):
    # Stable prefix of the SDL2 public SDL_Surface.
    _fields_ = [("flags", C.c_uint32), ("format", C.c_void_p),
                ("w", C.c_int), ("h", C.c_int)]


class Viewport:
    def __init__(self, fullscreen=False):
        self.sdl = C.CDLL("libSDL2-2.0.so.0")
        ptr, integer, uint = C.c_void_p, C.c_int, C.c_uint32
        for name, result, args in (
            ("SDL_Init", integer, [uint]),
            ("SDL_Quit", None, []),
            ("SDL_GetError", C.c_char_p, []),
            ("SDL_CreateWindow", ptr, [C.c_char_p, integer, integer, integer, integer, uint]),
            ("SDL_SetWindowTitle", None, [ptr, C.c_char_p]),
            ("SDL_SetWindowIcon", None, [ptr, ptr]),
            ("SDL_GetWindowSurface", C.POINTER(Surface), [ptr]),
            ("SDL_CreateRGBSurfaceFrom", ptr, [ptr, integer, integer, integer, integer, uint, uint, uint, uint]),
            ("SDL_SetSurfaceBlendMode", integer, [ptr, integer]),
            ("SDL_FreeSurface", None, [ptr]),
            ("SDL_FillRect", integer, [ptr, ptr, uint]),
            ("SDL_UpperBlitScaled", integer, [ptr, ptr, ptr, C.POINTER(Rect)]),
            ("SDL_UpdateWindowSurface", integer, [ptr]),
            ("SDL_SetWindowFullscreen", integer, [ptr, uint]),
            ("SDL_GetWindowFlags", uint, [ptr]),
            ("SDL_PollEvent", integer, [ptr]),
        ):
            fn = getattr(self.sdl, name)
            fn.restype, fn.argtypes = result, args
        self.check(self.sdl.SDL_Init(0x20))
        # SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI. Fullscreen adds SDL_WINDOW_FULLSCREEN_DESKTOP (0x1001):
        # the window covers the desktop at its own size and does not change the display mode. 876 x 648 is the
        # window's size when F11 leaves fullscreen.
        flags = 0x20 | 0x2000 | (0x1001 if fullscreen else 0)
        title = "Sloprano 64 - N64 mode"
        mode = os.environ.get("CONKER_PLAY_MODE")
        self.recording = None
        if mode == "Recording" and "CONKER_RECORDING_FD" in os.environ:
            self.recording = select.poll()
            self.recording.register(int(os.environ["CONKER_RECORDING_FD"]), select.POLLIN)
        if mode in ("Recording", "Replay"):
            title += " - " + mode
        self.window = self.sdl.SDL_CreateWindow(title.encode(), 0x2fff0000, 0x2fff0000, 876, 648, flags)
        if not self.window and fullscreen:
            self.warn("SDL did not open a fullscreen window ({}). The game starts in a normal window.")
            self.window = self.sdl.SDL_CreateWindow(title.encode(), 0x2fff0000, 0x2fff0000, 876, 648, flags & ~0x1001)
        self.handle(self.window)
        set_window_icon(self.sdl, self.window)
        self.pixels = b""
        self.size = (292, 216)

    @property
    def fullscreen(self):
        # SDL can open a normal window without an error, and the desktop can end fullscreen. So keep no copy.
        return bool(self.sdl.SDL_GetWindowFlags(self.window) & 1)

    def warn(self, text):
        print("Warning:", text.format(self.sdl.SDL_GetError().decode(errors="replace")), file=sys.stderr, flush=True)

    def handle(self, result):
        if not result:
            raise OSError(self.sdl.SDL_GetError().decode(errors="replace"))
        return result

    def check(self, result):
        if result < 0:
            raise OSError(self.sdl.SDL_GetError().decode(errors="replace"))

    def events(self):
        if self.recording is not None and self.recording.poll(0):
            self.sdl.SDL_SetWindowTitle(self.window, b"Sloprano 64 - N64 mode")
            self.recording = None
        # SDL_Event contains pointers and needs native alignment.
        event = (C.c_uint64 * 7)()
        while self.sdl.SDL_PollEvent(event):
            data = bytes(event)
            kind, = struct.unpack_from("=I", data)
            if kind == 0x100 or (kind == 0x200 and data[12] == 14):
                return False
            if kind == 0x300 and not data[13]:  # non-repeating SDL_KEYDOWN
                scan, = struct.unpack_from("=i", data, 16)
                mod, = struct.unpack_from("=H", data, 24)
                if scan == 41:
                    return False
                if scan == 68 or (scan in (40, 88) and mod & 0x300):
                    if self.sdl.SDL_SetWindowFullscreen(self.window, 0 if self.fullscreen else 0x1001) < 0:
                        # SDL then keeps the old state of the window.
                        self.warn("SDL refused to change fullscreen ({}). The window stays as it is.")
            if kind == 0x200 and data[12] in (3, 5, 6):
                self.draw()
        return True

    def field(self, width, height, pixels):
        self.pixels = pixels
        self.size = width, height
        return self.draw()

    def draw(self):
        target = self.handle(self.sdl.SDL_GetWindowSurface(self.window))
        self.check(self.sdl.SDL_FillRect(target, None, 0))
        width, height = self.size
        w, h = target.contents.w, target.contents.h
        scale = min(w / width, h / height)
        fw, fh = round(width * scale), round(height * scale)
        fit = Rect((w - fw) // 2, (h - fh) // 2, fw, fh)
        if self.pixels:
            surface = self.handle(self.sdl.SDL_CreateRGBSurfaceFrom(
                self.pixels, width, height, 16, width * 2, 0xf800, 0x07c0, 0x003e, 1))
            try:
                self.check(self.sdl.SDL_SetSurfaceBlendMode(surface, 0))
                self.check(self.sdl.SDL_UpperBlitScaled(surface, None, target, C.byref(fit)))
            finally:
                self.sdl.SDL_FreeSurface(surface)
        self.check(self.sdl.SDL_UpdateWindowSurface(self.window))
        return w, h, fit


class FieldReader:
    """Read VI fields on a helper thread and keep only the newest one.

    The game writes each field with blocking writes. If the window draws in the same loop, a slow draw stops the
    game, and its audio then falls behind real time. The helper thread empties the pipe at once, and the window
    skips a field that a newer field has replaced before the window could draw it."""

    def __init__(self, source):
        self.source = source
        self.ready = threading.Condition()
        self.latest = None
        self.finished = False
        self.error = None
        self.received = 0
        self.compare = os.environ.get("CONKER_LIVE_TRACE") == "hash"
        threading.Thread(target=self.run, daemon=True).start()

    def read(self, size):
        data = bytearray(size)
        view = memoryview(data)
        done = 0
        while done < size:
            n = self.source.readinto(view[done:])
            if not n:
                break
            done += n
        return bytes(data[:done])

    def run(self):
        try:
            while True:
                header = self.read(HEADER.size)
                if not header:
                    return
                if len(header) != HEADER.size:
                    raise ValueError("truncated software VI header")
                magic, field, width, height, blank = HEADER.unpack(header)
                if magic != 0x31574653 or not (0 < width <= 1024 and 0 < height <= 512 and blank <= 1):
                    raise ValueError("invalid software VI header")
                size = 0 if blank else width * height * 2
                pixels = self.read(size)
                if len(pixels) != size:
                    raise ValueError("truncated software VI pixels")
                with self.ready:
                    # Only a comparison needs every field, independent of drawing speed.
                    if self.compare:
                        self.ready.wait_for(lambda: self.latest is None)
                    self.latest = field, width, height, pixels
                    self.received += 1
                    self.ready.notify()
        except (OSError, ValueError) as exc:
            self.error = exc
        finally:
            with self.ready:
                self.finished = True
                self.ready.notify()

    def take(self, timeout):
        """Return the newest unshown field, or None. Raise EOFError after the last field."""
        with self.ready:
            if self.latest is None and not self.finished:
                self.ready.wait(timeout)
            latest, self.latest = self.latest, None
            if self.compare:
                self.ready.notify()
            if latest is None and self.finished:
                if self.error is not None:
                    raise self.error
                raise EOFError
            return latest


def present(source, viewport=None):
    # port/tools/play sets CONKER_FULLSCREEN: 1 by default, 0 with --window.
    viewport = viewport or Viewport(fullscreen=os.environ.get("CONKER_FULLSCREEN") == "1")
    fields = FieldReader(source)
    presented = 0
    try:
        while viewport.events():
            try:
                latest = fields.take(.016)
            except EOFError:
                return
            if latest is None:
                continue
            field, width, height, pixels = latest
            w, h, fit = viewport.field(width, height, pixels)
            presented += 1
            # One trace line for each field shown. Before the reader thread there was one line for each field
            # received; now a field that a newer one replaced before the window drew it has no line.
            if fields.compare or os.environ.get("CONKER_LIVE_TRACE") == "1":
                digest = f" hash={zlib.crc32(pixels):08x}" if fields.compare else ""
                print(f"Software VI field={field} {width}x{height} blank={int(not pixels)} viewport={w}x{h} "
                      f"fit={fit.x},{fit.y},{fit.w},{fit.h}{digest}", file=sys.stderr)
    finally:
        if fields.received:
            print(f"Software video: fields={fields.received} shown={presented}", file=sys.stderr)
        viewport.sdl.SDL_Quit()


if __name__ == "__main__":
    try:
        fcntl.fcntl(0, fcntl.F_SETPIPE_SZ, PIPE_BYTES)
    except OSError:
        pass  # not a pipe, or a lower limit: the game then waits for the reader more often
    try:
        with os.fdopen(0, "rb", buffering=0) as source:
            present(source)
    except (OSError, ValueError) as exc:
        sys.exit(str(exc))
