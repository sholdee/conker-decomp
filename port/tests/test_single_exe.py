"""The payload of the Windows single .exe (port/package/single_exe.py), without the compiler and Wine. The start
program itself has its tests under Wine: port/package/starter/test_starter.py."""
import hashlib
from pathlib import Path
import re
import struct
import sys
import tempfile
import unittest
from unittest import mock
import zlib

PORT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(PORT / "package"), str(PORT / "tools")]
import single_exe
import windows

ICON = PORT / "package/icon"
SIZES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]  # the images of Sloprano64.ico, in its order
FILES = [("python.exe", b"MZ" + bytes(100)), ("start.py", b"print()\n"), ("licenses/NOTICE.txt", b"n"),
         ("Jörg/日本/x.bin", bytes(range(256))), ("empty.txt", b"")]


class Payload(unittest.TestCase):
    def test_the_format(self):
        data = single_exe.payload(FILES)
        self.assertEqual(data[:8], b"S64PACK1")
        count, size = struct.unpack_from("<II", data, 8)
        self.assertEqual(count, len(FILES))
        self.assertEqual(size, sum(44 + len(n.encode()) for n, _ in FILES))
        self.assertEqual(len(data), 16 + size + sum(len(c) for _, c in FILES))
        length, method, zero, content, digest = struct.unpack_from("<HBBQ32s", data, 16)
        self.assertEqual((length, method, zero, content, digest),
                         (10, single_exe.STORED, 0, 102, hashlib.sha256(FILES[0][1]).digest()))
        self.assertEqual(single_exe.read_payload(data), FILES)

    def test_a_damaged_payload_does_not_read(self):
        data = single_exe.payload(FILES)
        for damaged in data[:-1], data + b"x", data.replace(b"print()", b"print(1"), b"S64PACK2" + data[8:]:
            with self.subTest(damaged=damaged[-20:]), self.assertRaises((ValueError, struct.error)):
                single_exe.read_payload(damaged)

    def test_names_outside_the_folder_are_refused(self):
        for name in "", "/abs", "a/../b", "./a", "a//b", "a\\b", "C:x", "a/", "a?", "a\nb":
            with self.subTest(name), self.assertRaisesRegex(ValueError, "not a plain relative name"):
                single_exe.payload([(name, b"")])
        with self.assertRaisesRegex(ValueError, "only in case"):
            single_exe.payload([("A.txt", b""), ("a.txt", b"")])

    def test_the_version_must_be_a_version(self):
        with tempfile.TemporaryDirectory() as work:
            for version in "1.0", "01.0.0", "1.00.0", "1.0.4294967296", "1.0.0-test":
                with self.subTest(version), self.assertRaisesRegex(ValueError, "version"):
                    single_exe.build_payload(b"", version, Path(work) / "x.exe", Path(work))

    def test_the_payload_is_zero_for_the_search(self):
        payload = single_exe.payload(FILES)
        program = b"MZ code" + payload + b"tail"
        self.assertEqual(single_exe.without_payload(program, payload), b"MZ code" + bytes(len(payload)) + b"tail")
        for bad in b"MZ", b"MZ" + payload + payload:
            with self.subTest(len(bad)), self.assertRaisesRegex(ValueError, "exactly once"):
                single_exe.without_payload(bad, payload)


class Package(unittest.TestCase):
    def test_program_is_the_top_of_the_runtime_folder(self):
        files = windows.read_list()
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            for name in files:
                (folder / name).parent.mkdir(parents=True, exist_ok=True)
                (folder / name).write_bytes(name.encode())
            inside = single_exe.package_files(folder, files)
        names = [name for name, _ in inside]
        self.assertEqual(len(names), len(files))
        for name in "sloprano64.exe", "conker.exe", "version.txt", "README.txt", "licenses/NOTICE.txt":
            self.assertIn(name, names)
        self.assertFalse([n for n in names if n.startswith("program/") or n.endswith(".bat")])
        self.assertEqual({single_exe.package_name(n) for n in names}, set(files))
        self.assertEqual(single_exe.payload(inside), single_exe.payload(inside))  # the same files, the same bytes

    def test_the_file_names(self):
        test = {"version": "1.0.0", "holder": "x", "release": False}
        self.assertEqual(windows.exe_name(test, "abc123def"), "Sloprano64-1.0.0-test.abc123def.exe")
        self.assertEqual(windows.exe_name(dict(test, release=True), "abc123def"), "Sloprano64-1.0.0.exe")

    def test_the_programs_that_a_player_sees_hold_the_icon(self):
        files = windows.read_list()
        self.assertEqual(windows.ICON_PROGRAMS,
                         ("program/sloprano64.exe", "program/conker-play.exe", "program/presenter.exe"))
        self.assertTrue(set(windows.ICON_PROGRAMS) <= set(files))  # conker.exe opens no window
        with mock.patch.object(single_exe, "program_icon", return_value=single_exe.icon()):
            windows.check_icon("x.exe", b"MZ")
        with mock.patch.object(single_exe, "program_icon", return_value=b"other"), \
                self.assertRaisesRegex(windows.Stop, "^x.exe: icon group 1 of the program icon: it is not Sloprano64.ico"):
            windows.check_icon("x.exe", b"MZ")
        with self.assertRaisesRegex(windows.Stop, "^x.exe: icon group 1 of the program icon: not a PE program"):
            windows.check_icon("x.exe", b"MZ" + bytes(100))

    def test_a_build_of_the_starter_tests_is_refused(self):
        with tempfile.TemporaryDirectory() as work:
            program = Path(work) / "x.exe"
            program.write_bytes(b"MZ" + "S64_TEST_PAUSE_MS".encode("utf-16-le") + bytes(8))
            with self.assertRaisesRegex(windows.Stop, "build of the starter tests"):
                windows.check_exe(program, Path(work), {}, None, {"release": False})

    def test_the_build_folder_is_new_for_each_build(self):
        source = (PORT / "package/windows.py").read_text()
        self.assertNotIn('"exe-build"', source)  # a fixed folder under --out could hold files of someone else
        self.assertIn('tempfile.TemporaryDirectory(prefix="exe-build-", dir=args.out)', source)

    def test_the_starter_uses_only_system_libraries(self):
        source = (PORT / "package/starter/starter.c").read_text()
        self.assertEqual(sorted(set(__import__("re").findall(r"#include <([^>]+)>", source))),
                         ["bcrypt.h", "shellapi.h", "stdarg.h", "stdint.h", "stdio.h", "string.h", "wchar.h",
                          "windows.h"])
        self.assertNotIn("miniz", source)


def png_pixels(path):
    """(width, height, RGBA rows from the top) of an 8-bit RGBA PNG without interlace, the form of the icon's files."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path} is not a PNG")
    at, header, compressed = 8, None, b""
    while at < len(data):
        length, kind = struct.unpack_from(">I4s", data, at)
        body = data[at + 8:at + 8 + length]
        header = struct.unpack(">IIBBBBB", body) if kind == b"IHDR" else header
        compressed += body if kind == b"IDAT" else b""
        at += 12 + length
    width, height, depth, color, _, _, interlace = header
    if (depth, color, interlace) != (8, 6, 0):
        raise ValueError(f"{path}: not 8-bit RGBA without interlace")
    raw, stride, out, prior = zlib.decompress(compressed), 4 * width, bytearray(), bytearray(4 * width)
    for y in range(height):
        kind, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a, b = line[i - 4] if i >= 4 else 0, prior[i]
            c = prior[i - 4] if i >= 4 else 0
            if kind == 1:
                line[i] = (line[i] + a) & 255
            elif kind == 2:
                line[i] = (line[i] + b) & 255
            elif kind == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif kind == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        out += line
        prior = line
    return width, height, bytes(out)


def ico_images(data):
    """[(side, RGBA rows from the top)] of an .ico of 32-bit bitmaps, in the order of its list."""
    reserved, kind, count = struct.unpack_from("<HHH", data)
    if (reserved, kind) != (0, 1):
        raise ValueError("not an .ico")
    out = []
    for i in range(count):
        width, height, colors, _, planes, bits, size, at = struct.unpack_from("<BBBBHHII", data, 6 + 16 * i)
        side = width or 256
        header = struct.unpack_from("<IiiHHIIiiII", data, at)
        if (height or 256, colors, planes, bits) != (side, 0, 1, 32) or header[:6] != (40, side, 2 * side, 1, 32, 0) \
                or size != 40 + 4 * side * side + (side + 31) // 32 * 4 * side:
            raise ValueError(f"image {i}: not a 32-bit bitmap of {side} pixels with its mask")
        rows = [data[at + 40 + 4 * side * y:at + 40 + 4 * side * (y + 1)] for y in range(side)][::-1]  # from the bottom
        out.append((side, b"".join(bytes((p[2], p[1], p[0], p[3])) for row in rows for p in zip(*[iter(row)] * 4))))
    return out


class Icon(unittest.TestCase):
    """The program icon is the project's own artwork (port/package/icon/README.md), copied unchanged."""

    def test_the_files_are_those_of_the_readme(self):
        listed = dict(line.split()[::-1] for line in (ICON / "README.md").read_text().splitlines()
                      if re.fullmatch(r"[0-9a-f]{64}  \S+", line))
        found = {p.relative_to(ICON).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                 for p in ICON.rglob("*") if p.is_file() and p.name != "README.md"}
        self.assertEqual(found, listed)
        self.assertEqual(sorted(found), ["Sloprano64-master.png", "Sloprano64.icns", "Sloprano64.ico",
                                         *sorted(f"png/sloprano64-{n}.png" for n in SIZES[:-1] + [256, 512, 1024])])

    def test_the_ico_has_ten_sizes_of_32_bits(self):
        self.assertEqual([side for side, _ in ico_images((ICON / "Sloprano64.ico").read_bytes())], SIZES)

    def test_each_image_of_the_ico_is_its_png(self):
        for side, pixels in ico_images((ICON / "Sloprano64.ico").read_bytes()):
            with self.subTest(side):
                self.assertEqual(png_pixels(ICON / f"png/sloprano64-{side}.png"), (side, side, pixels))

    def test_the_icon_is_transparent_around_the_picture(self):
        for side, pixels in ico_images((ICON / "Sloprano64.ico").read_bytes()):
            alpha = pixels[3::4]
            with self.subTest(side):
                self.assertEqual({alpha[0], alpha[side - 1], alpha[-side], alpha[-1]}, {0})  # the four corners
                self.assertIn(255, alpha)
                self.assertTrue(set(alpha) - {0, 255})  # soft edges
        for name in ["Sloprano64-master.png", *(f"png/sloprano64-{n}.png" for n in (512, 1024))]:
            data = (ICON / name).read_bytes()
            with self.subTest(name):
                kind, width, height, depth, color = struct.unpack_from(">4sIIBB", data, 12)
                self.assertEqual((kind, width, depth, color), (b"IHDR", height, 8, 6))  # square, 8-bit RGBA

    def test_the_single_exe_takes_the_projects_ico(self):
        self.assertEqual(single_exe.icon(), (ICON / "Sloprano64.ico").read_bytes())
        with tempfile.TemporaryDirectory() as work, mock.patch.object(single_exe.subprocess, "run") as run:
            single_exe.build_payload(b"payload", "1.0.0", Path(work) / "x.exe", Path(work))
            self.assertEqual((Path(work) / "starter.ico").read_bytes(), (ICON / "Sloprano64.ico").read_bytes())
            self.assertIn('1 ICON "starter.ico"', (Path(work) / "payload.rc").read_text().splitlines())
            self.assertEqual(run.call_count, 2)  # windres and the compiler

    def test_the_icon_of_a_program_is_its_group(self):
        """single_exe.program_icon makes the .ico again from group 1 and its images, which a test PE holds here."""
        ico = (ICON / "Sloprano64.ico").read_bytes()
        count = struct.unpack_from("<H", ico, 4)[0]
        entries = [struct.unpack_from("<BBBBHHII", ico, 6 + 16 * i) for i in range(count)]
        group = struct.pack("<HHH", 0, 1, count) + b"".join(
            struct.pack("<BBBBHHIH", *e[:7], 10 + i) for i, e in enumerate(entries))
        resources = {(14, 1): group, **{(3, 10 + i): ico[e[7]:e[7] + e[6]] for i, e in enumerate(entries)}}
        with mock.patch.object(single_exe, "read_resource", lambda program, kind, ident: resources[kind, ident]), \
                mock.patch.object(single_exe, "resource_ids", lambda program, kind: sorted(
                    ident for k, ident in resources if k == kind)):
            self.assertEqual(single_exe.program_icon(b"MZ"), ico)
            # Windows (and SDL) can take the first group of a program, so a second group fails.
            resources[14, 0] = group
            with self.assertRaisesRegex(ValueError, "icon groups"):
                single_exe.program_icon(b"MZ")
            del resources[14, 0]
            # An icon that the group does not name fails too, as in iconcheck.py.
            resources[3, 99] = resources[3, 10]
            with self.assertRaisesRegex(ValueError, "icons"):
                single_exe.program_icon(b"MZ")
            del resources[3, 99]
            resources[3, 12] = resources[3, 12][:-1] + b"x"
            self.assertNotEqual(single_exe.program_icon(b"MZ"), ico)


if __name__ == "__main__":
    unittest.main()
