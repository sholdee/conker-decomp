"""Exercise software window pixels and input using SDL's dummy video device."""
from contextlib import redirect_stderr
import ctypes as C
from io import StringIO
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import threading
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from live_video import FieldReader, Surface, Viewport, present


class PixelSurface(C.Structure):
    _fields_ = Surface._fields_ + [("pitch", C.c_int), ("pixels", C.c_void_p)]


class LiveVideoTest(unittest.TestCase):
    def setUp(self):
        try:
            C.CDLL("libSDL2-2.0.so.0")
        except OSError as exc:
            self.skipTest(f"Host SDL integration requires SDL2 ({exc})")
        self.env = patch.dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
        self.env.start()
        self.addCleanup(self.env.stop)
        self.view = Viewport()
        self.sdl = self.view.sdl
        self.addCleanup(self.sdl.SDL_Quit)
        self.sdl.SDL_GetRGB.argtypes = [C.c_uint32, C.c_void_p, *([C.POINTER(C.c_uint8)] * 3)]
        self.sdl.SDL_PushEvent.argtypes = [C.c_void_p]

    def test_window_icon(self):
        """The Python presenter sets the program's icon on its window: the 128 x 128 image of the .ico, as
        port/front/window_icon.h does for the C++ presenter."""
        import live_video
        ico = (Path(__file__).resolve().parents[1] / "package/icon/Sloprano64.ico").read_bytes()
        entry = next(6 + 16 * i for i in range(struct.unpack_from("<H", ico, 4)[0]) if ico[6 + 16 * i] == 128)
        at = struct.unpack_from("<I", ico, entry + 12)[0] + 40
        rows = [ico[at + 512 * (127 - y):at + 512 * (128 - y)] for y in range(128)]  # the bitmap starts at the bottom
        icons = []
        real = live_video.set_window_icon

        def record(sdl, window):
            def icon(win, surface):
                image = C.cast(surface, C.POINTER(PixelSurface)).contents
                self.sdl.SDL_MapRGBA.argtypes = [C.c_void_p, *([C.c_uint8] * 4)]
                # BGRA bytes in memory: the format maps blue, green, red and alpha to those bytes.
                pixel = struct.pack("<I", self.sdl.SDL_MapRGBA(image.format, 3, 2, 1, 4))
                icons.append((win, image.w, image.h, pixel,
                              [C.string_at(image.pixels + image.pitch * y, 512) for y in range(image.h)]))
            sdl.SDL_SetWindowIcon = icon
            real(sdl, window)
        with patch.object(live_video, "set_window_icon", record):
            view = Viewport()
        self.assertEqual(len(icons), 1)
        window, w, h, pixel, pixels = icons[0]
        self.assertEqual((window, w, h, pixel), (view.window, 128, 128, bytes([1, 2, 3, 4])))
        self.assertEqual(pixels, rows)

    def test_window_title(self):
        self.sdl.SDL_GetWindowTitle.argtypes = [C.c_void_p]
        self.sdl.SDL_GetWindowTitle.restype = C.c_char_p
        for mode in ("", "Recording", "Replay"):
            with self.subTest(mode=mode), patch.dict(os.environ, CONKER_PLAY_MODE=mode):
                view = Viewport()
                title = b"Sloprano 64 - N64 mode" + (b" - " + mode.encode() if mode else b"")
                self.assertEqual(self.sdl.SDL_GetWindowTitle(view.window), title)

    def test_window_title_when_automatic_recording_ends(self):
        self.sdl.SDL_GetWindowTitle.argtypes = [C.c_void_p]
        self.sdl.SDL_GetWindowTitle.restype = C.c_char_p
        reader, writer = os.pipe()
        with os.fdopen(reader, "rb"), os.fdopen(writer, "wb") as recording:
            with patch.dict(os.environ, CONKER_PLAY_MODE="Recording", CONKER_RECORDING_FD=str(reader)):
                view = Viewport()
                view.events()
                self.assertEqual(self.sdl.SDL_GetWindowTitle(view.window), b"Sloprano 64 - N64 mode - Recording")
                recording.close()
                view.events()
                self.assertEqual(self.sdl.SDL_GetWindowTitle(view.window), b"Sloprano 64 - N64 mode")

    def test_centered_colors_and_vi_black(self):
        self.view.field(2, 1, struct.pack("<2H", 0xf800, 0x003f))
        target = C.cast(self.sdl.SDL_GetWindowSurface(self.view.window), C.POINTER(PixelSurface)).contents
        # The dummy window uses four bytes per pixel.
        def color(x, y):
            value = C.c_uint32.from_address(target.pixels + target.pitch * y + x * 4)
            r, g, b = C.c_uint8(), C.c_uint8(), C.c_uint8()
            self.sdl.SDL_GetRGB(value, target.format, C.byref(r), C.byref(g), C.byref(b))
            return r.value, g.value, b.value

        self.assertEqual(color(100, 0), (0, 0, 0))
        self.assertEqual(color(100, 300), (255, 0, 0))
        self.assertEqual(color(800, 300), (0, 0, 255))
        self.view.field(2, 1, b"")
        self.assertEqual(color(100, 300), (0, 0, 0))

    def test_escape_during_partial_video_packet(self):
        reader, writer = os.pipe()
        with os.fdopen(reader, "rb", buffering=0) as source, os.fdopen(writer, "wb", buffering=0) as stream:
            stream.write(b"S")
            def escape():
                data = bytearray(56)
                struct.pack_into("=I", data, 0, 0x300)
                struct.pack_into("=i", data, 16, 41)
                self.sdl.SDL_PushEvent(bytes(data))

            key = threading.Timer(.05, escape)
            key.start()
            done = threading.Event()
            # A regressed window would wait for the rest of the packet. Report it as a failure.
            runner = threading.Thread(target=lambda: (present(source, self.view), done.set()), daemon=True)
            runner.start()
            try:
                self.assertTrue(done.wait(2), "Escape did not close the window during a partial packet")
            finally:
                key.join()

    def test_reader_keeps_only_the_newest_field(self):
        reader, writer = os.pipe()
        with os.fdopen(reader, "rb", buffering=0) as source, os.fdopen(writer, "wb", buffering=0) as stream:
            fields = FieldReader(source)
            for field in range(3):
                stream.write(struct.pack("<5I", 0x31574653, field, 2, 1, 0) + struct.pack("<2H", field, field))
            stream.write(struct.pack("<5I", 0x31574653, 3, 2, 1, 1))
            stream.close()
            seen = []
            while True:
                try:
                    latest = fields.take(1)
                except EOFError:
                    break
                if latest is not None:
                    seen.append(latest)
            self.assertEqual(fields.received, 4)
            # The window may draw an older field if it asks before the next one arrives, but it never draws a
            # field after a newer one, and the last field it draws is the last field sent.
            self.assertEqual([f[0] for f in seen], sorted(f[0] for f in seen))
            self.assertEqual(seen[-1], (3, 2, 1, b""))

    @staticmethod
    def write_fields(stream, count):
        # Fields 0 to count - 1, 2 x 1 pixels each, both pixels set to the field number.
        for field in range(count):
            stream.write(struct.pack("<5I", 0x31574653, field, 2, 1, 0) + struct.pack("<2H", field, field))

    @staticmethod
    def wait_finished(fields):
        with fields.ready:
            if not fields.ready.wait_for(lambda: fields.finished, 2):
                raise AssertionError("the reader did not reach the end of the stream")

    def test_a_reader_ahead_of_the_window_skips_to_the_newest_field(self):
        reader, writer = os.pipe()
        with os.fdopen(reader, "rb", buffering=0) as source, os.fdopen(writer, "wb", buffering=0) as stream:
            fields = FieldReader(source)
            self.write_fields(stream, 3)
            stream.close()
            # The window asks only after the reader has read every field, as a window that is still drawing would.
            self.wait_finished(fields)
            self.assertEqual(fields.received, 3)
            self.assertEqual(fields.take(0), (2, 2, 1, struct.pack("<2H", 2, 2)))
            with self.assertRaises(EOFError):
                fields.take(0)

    def test_a_slow_window_shows_only_the_newest_field(self):
        drawn = []
        draw = self.view.field

        def field(width, height, pixels):
            drawn.append(pixels)
            return draw(width, height, pixels)

        class LateWindow(FieldReader):
            # The window's first request comes after the game has written every field.
            def __init__(reader, source):
                super().__init__(source)
                self.wait_finished(reader)

        reader, writer = os.pipe()
        with os.fdopen(reader, "rb", buffering=0) as source, os.fdopen(writer, "wb", buffering=0) as stream:
            self.write_fields(stream, 4)
            stream.close()
            with patch.object(self.view, "field", field), patch("live_video.FieldReader", LateWindow):
                present(source, self.view)
        self.assertEqual(drawn, [struct.pack("<2H", 3, 3)])

    def test_reader_reports_a_truncated_field(self):
        reader, writer = os.pipe()
        with os.fdopen(reader, "rb", buffering=0) as source, os.fdopen(writer, "wb", buffering=0) as stream:
            fields = FieldReader(source)
            stream.write(struct.pack("<5I", 0x31574653, 0, 2, 1, 0) + b"xy")
            stream.close()
            with self.assertRaisesRegex(ValueError, "truncated software VI pixels"):
                while fields.take(1) is None:
                    pass

    def test_window_keys(self):
        def press(scan, mod=0, repeat=0):
            data = bytearray(56)
            struct.pack_into("=I", data, 0, 0x300)
            data[13] = repeat
            struct.pack_into("=i", data, 16, scan)
            struct.pack_into("=H", data, 24, mod)
            self.assertEqual(self.sdl.SDL_PushEvent(bytes(data)), 1)
            return self.view.events()

        self.assertTrue(press(68))
        self.assertTrue(self.view.fullscreen)
        self.assertTrue(press(68, repeat=1))  # a held F11
        self.assertTrue(self.view.fullscreen)
        self.assertTrue(press(40, 0x100))
        self.assertFalse(self.view.fullscreen)
        for enter in (40, 88):
            self.assertTrue(press(enter))  # without Alt
            self.assertFalse(self.view.fullscreen)
        self.assertTrue(press(88, 0x200))
        self.assertTrue(self.view.fullscreen)
        self.assertFalse(press(41))

    def test_refused_fullscreen(self):
        create, change = self.view.sdl.SDL_CreateWindow, self.view.sdl.SDL_SetWindowFullscreen
        key = bytearray(56)
        struct.pack_into("=I", key, 0, 0x300)
        struct.pack_into("=i", key, 16, 68)  # F11

        def press(view):
            self.assertEqual(self.sdl.SDL_PushEvent(bytes(key)), 1)
            with redirect_stderr(StringIO()) as terminal:
                self.assertTrue(view.events())
            return view.fullscreen, terminal.getvalue().count("Warning: SDL refused to change fullscreen")

        with patch("live_video.C.CDLL", return_value=self.view.sdl), \
                patch.object(self.view.sdl, "SDL_CreateWindow", side_effect=lambda *args: (
                    None if args[-1] & 1 else create(*args))) as opened, redirect_stderr(StringIO()) as terminal:
            view = Viewport(fullscreen=True)
        self.assertEqual((view.fullscreen, opened.call_count), (False, 2))
        self.assertEqual(terminal.getvalue().count("Warning: SDL did not open a fullscreen window"), 1)
        with patch.object(self.view.sdl, "SDL_SetWindowFullscreen", return_value=-1):
            view.sdl = self.view.sdl
            self.assertEqual(press(view), (False, 1))
        self.assertIs(self.view.sdl.SDL_SetWindowFullscreen, change)
        self.assertEqual(press(view), (True, 0))
        with patch.object(self.view.sdl, "SDL_SetWindowFullscreen", return_value=-1):
            self.assertEqual(press(view), (True, 1))
        change(view.window, 0)  # The desktop can end fullscreen without a key.
        self.assertEqual(press(view), (True, 0))
        # SDL 2.32 opens a normal window if it refuses fullscreen at the start, and gives no error.
        with patch("live_video.C.CDLL", return_value=self.view.sdl), \
                patch.object(self.view.sdl, "SDL_CreateWindow",
                             side_effect=lambda *args: create(*args[:-1], args[-1] & ~0x1001)):
            view = Viewport(fullscreen=True)
        self.assertFalse(view.fullscreen)
        self.assertEqual(press(view), (True, 0))

    def test_fullscreen_at_desktop_size_then_window(self):
        class Mode(C.Structure):
            _fields_ = [("format", C.c_uint32), ("w", C.c_int), ("h", C.c_int), ("refresh", C.c_int),
                        ("data", C.c_void_p)]
        desktop = Mode()
        self.assertEqual(self.sdl.SDL_GetDesktopDisplayMode(0, C.byref(desktop)), 0)
        view = Viewport(fullscreen=True)
        self.assertTrue(view.fullscreen)
        w, h, _ = view.field(2, 1, struct.pack("<2H", 0xf800, 0x003f))
        self.assertEqual((w, h), (desktop.w, desktop.h))
        data = bytearray(56)
        struct.pack_into("=I", data, 0, 0x300)
        struct.pack_into("=i", data, 16, 68)  # F11 leaves fullscreen
        self.assertEqual(self.sdl.SDL_PushEvent(bytes(data)), 1)
        self.assertTrue(view.events())
        self.assertFalse(view.fullscreen)
        self.assertEqual(view.draw()[:2], (876, 648))


class RT64TitleTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("clang") or shutil.which("c++"), "the RT64 window test requires C++")
    def test_window_title_when_automatic_recording_ends(self):
        # Compile the visible window setup and the title update from the VI loop.
        # Stand in for SDL so that this exercises the actual wiring without Vulkan.
        include = Path(__file__).resolve().parents[1] / "rt64"
        live = (include / "live.cpp").read_text()
        setup = live[live.index("const char *recordingFd"):live.index("std::unique_ptr<FrameCompare> compare;")]
        update = live[live.index("presentations++;"):live.index("bool trace =")]
        source = """
#include <poll.h>
#include <stdio.h>
#include <unistd.h>
#include "live_title.h"
struct Window { const char *title; };
void SDL_SetWindowTitle(Window *window, const char *title) { window->title = title; }
int main() {
    int channel[2];
    if (pipe(channel)) return 1;
    char fd[32];
    snprintf(fd, sizeof(fd), "%d", channel[0]);
    setenv("CONKER_RECORDING_FD", fd, 1);
    Window visible, *hidden = nullptr;
    bool compareDir = false;
    int presentations = 0;
    #define openWindow(title, ...) (visible = Window{title}, &visible)
    """ + setup + """
    for (int field = 0; field < 2; ++field) {
        if (field == 1) close(channel[1]);
        """ + update + """
        puts(window->title);
    }
}
"""
        with tempfile.TemporaryDirectory() as work:
            probe = Path(work) / "window"
            subprocess.run([shutil.which("clang") or "c++", "-x", "c++", "-I", include, "-", "-o", probe],
                           check=True, text=True, input=source)
            env = dict(os.environ, CONKER_PLAY_MODE="Recording")
            titles = subprocess.check_output([probe], env=env, text=True)
            self.assertEqual(titles.splitlines(), ["Sloprano 64 - Vulkan - Recording", "Sloprano 64 - Vulkan"])

    @unittest.skipUnless(shutil.which("cc"), "the standalone RT64 title test requires a C compiler")
    def test_window_title(self):
        # RT64 creates a Vulkan window before the visible window. The SDL dummy driver cannot create it.
        include = Path(__file__).resolve().parents[1] / "rt64"
        with tempfile.TemporaryDirectory() as work:
            probe = Path(work) / "title"
            subprocess.run(["cc", "-x", "c", "-I", include, "-", "-o", probe], check=True, text=True,
                           input='#include <stdio.h>\n#include "live_title.h"\n'
                                 'int main(void) { puts(rt64WindowTitle(getenv("CONKER_PLAY_MODE"))); }')
            for mode in ("", "Recording", "Replay"):
                with self.subTest(mode=mode):
                    result = subprocess.check_output([probe], env=dict(os.environ, CONKER_PLAY_MODE=mode), text=True)
                    expected = "Sloprano 64 - Vulkan" + (" - " + mode if mode else "")
                    self.assertEqual(result.rstrip("\n"), expected)


if __name__ == "__main__":
    unittest.main()
