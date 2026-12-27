"""The shared checks of the packages (port/package: romequal.py, release.ini, allowcheck.py, the licenses)."""
import hashlib
import io
import os
from pathlib import Path
import random
import re
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import textwrap
import time
import types
import unittest
from unittest.mock import patch

PORT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(PORT / "package"), str(PORT / "tools")]
import allowcheck
import appimage
import romequal
import windows
import wine_test

TABLE = bytes(i * 7 % 251 for i in range(400))
NOTICE = """Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.

Developed at SunPro, a Sun Microsystems, Inc. business.
Permission to use, copy, modify, and distribute this
software is freely granted, provided that this notice
is preserved.
"""
SOURCE = "/*\n * ====\n * " + NOTICE.replace("\n", "\n * ").rstrip(" *") + " * ====\n */\n\nint x;\n"


def overlapping(window, seed=994):
    """(sources, data): data holds a copy of 1.5 * window bytes of A, and inside it the start of a copy of
    2 * window - 1 bytes of B that ends before B's next indexed window. The search without overlaps goes on at the end
    of the first copy and misses the second one."""
    rng, w = random.Random(seed), window
    a, b = bytearray(rng.randbytes(4 * w)), bytearray(rng.randbytes(4 * w))
    b[w:2 * w] = a[w // 2:w // 2 + w]
    b[w - 1] = a[w // 2 - 1] ^ 1
    data = bytes(rng.randbytes(w) + a[0:w + w // 2] + b[2 * w:3 * w - 1] + bytes([b[3 * w - 1] ^ 1]) + rng.randbytes(w))
    assert data[w + w // 2:w + w // 2 + 2 * w - 1] == bytes(b[w:3 * w - 1])
    return [("A", bytes(a)), ("game/rzip/data/0000.bin", bytes(b))], data


def fake_game_index(sources):
    """romequal.game_index on made-up sources, with its window and overlaps."""
    def game_index(rom, extracted, window=romequal.WINDOW, overlaps=False):
        index = romequal.new_index(window, overlaps)
        for name, data in sources:
            index.add(name, data)
        return index
    return game_index


class Folder(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def write(self, name, data):
        path = self.folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data if isinstance(data, bytes) else data.encode())
        return path


class Release(Folder):
    def test_the_committed_settings_are_good(self):
        """With both values of release. A true by mistake stops here: it needs the line release_version too."""
        settings = romequal.release_settings()
        self.assertEqual(settings["holder"], "the Sloprano 64 authors")
        self.assertIs(type(settings["release"]), bool)

    def test_a_release_names_its_version_twice(self):
        """Only a maintainer makes a release. One changed word must not do it, and neither must the line of an earlier
        release."""
        text = "[package]\nversion = 1.2.3\nholder = a\nrelease = {}\n"
        for release, line, stop in (("true", "", "needs the line release_version = 1.2.3"),
                                    ("true", "release_version = 1.2.2\n", "needs the line release_version = 1.2.3"),
                                    ("false", "release_version = 1.2.3\n", "release_version is only for a release")):
            with self.subTest(release=release, line=line), self.assertRaisesRegex(romequal.Stop, stop):
                romequal.release_settings(self.write("release.ini", text.format(release) + line))
        good = self.write("release.ini", text.format("true") + "release_version = 1.2.3\n")
        self.assertEqual(romequal.release_settings(good), {"version": "1.2.3", "holder": "a", "release": True})

    def test_bad_settings_stop(self):
        for text, stop in (("", "missing"), ("[package]\nholder = a\nrelease = false\n", "version"),
                           ("[package]\nversion = 1.0\nholder = a\nrelease = false\n", "1.2.3"),
                           ("[package]\nversion = 1.0.0\nholder = a\nrelease = maybe\n", "boolean"),
                           ("[package]\nversion = 1.0.0\nholder =\nrelease = false\n", "holder"),
                           ("[package]\nversion = 1.0.0\nholder = a\n", "release is missing")):
            with self.subTest(text), self.assertRaisesRegex(romequal.Stop, stop):
                romequal.release_settings(self.write("release.ini", text))
        self.assertTrue(romequal.release_settings(self.write(
            "release.ini", "[package]\nversion = 2.3.4\nholder = Ann\nrelease = true\nrelease_version = 2.3.4\n"))["release"])

    def test_the_version_text(self):
        test = {"version": "1.0.0", "holder": "x", "release": False}
        self.assertEqual(windows.version_text(test, "abc123def"),
                         "Sloprano 64 1.0.0 for Windows, test package, commit abc123def\n")
        self.assertEqual(windows.version_text(dict(test, release=True), "abc123def"),
                         "Sloprano 64 1.0.0 for Windows\n")

    def test_the_launcher_reads_the_kind_of_a_package(self):
        """A release does not record by default, and the launcher asks version.txt which it is."""
        files = {"program/version.txt": "version:"}
        test, release = ({"version": "1.0.0", "holder": "x", "release": flag} for flag in (False, True))
        for packager in windows, appimage:
            for settings, other, stop in (test, release, "as a release"), (release, test, "as a test package"):
                with self.subTest(packager=packager.__name__, stop=stop):
                    text = packager.version_text(settings, "abc123def")
                    self.assertEqual(windows.is_release(text), settings["release"])
                    self.write("program/version.txt", text)
                    windows.check_licenses(self.folder, files, settings)
                    with self.assertRaisesRegex(windows.Stop, stop):
                        windows.check_licenses(self.folder, files, other)
        for text in ("Sloprano 64 1.0.0 for Windows (abc123def)\n", "Sloprano 64 1.0.0 for Linux, commit abc123def\n",
                     "Sloprano 64 1.0.1 for Windows\n", "Sloprano 64 1.0.0 for Windows\nabc123def\n"):
            self.write("program/version.txt", text)
            with self.subTest(text), self.assertRaisesRegex(windows.Stop, "a release holds only .* no commit"):
                windows.check_licenses(self.folder, files, release)
        self.assertFalse(windows.is_release("a development build\n"))


class Licenses(Folder):
    def test_the_license_names_the_holder_of_the_settings(self):
        text = (windows.REPO / "LICENSE").read_text(encoding="utf-8")
        made = windows.license_text(text, "the Sloprano 64 authors")
        self.assertIn("Copyright (c) 2026 the Sloprano 64 authors\n", made)
        self.assertEqual(windows.license_holder(made), "the Sloprano 64 authors")
        self.assertEqual(made.replace("the Sloprano 64 authors", windows.license_holder(text)), text)

    def test_a_license_without_one_copyright_line_stops(self):
        for text in "MIT License\n", "Copyright (c) 2026 a\nCopyright (c) 2026 b\n":
            with self.subTest(text), self.assertRaisesRegex(windows.Stop, "not one"):
                windows.license_text(text, "x")

    def test_the_test_line_of_the_notice(self):
        text = (windows.HERE / "NOTICE.txt").read_text(encoding="utf-8")
        self.assertEqual(windows.notice_text(text, False), text)
        release = windows.notice_text(text, True)
        self.assertNotIn(windows.TEST_LINE, release)
        self.assertEqual(len(release.split("\n")), len(text.split("\n")) - 1)
        with self.assertRaisesRegex(windows.Stop, "must hold this line once"):
            windows.notice_text(text.replace(windows.TEST_LINE, "A release."), False)

    def test_the_package_check_reads_the_licenses(self):
        files = {"licenses/Sloprano64.txt": "license:", "licenses/NOTICE.txt": "port/package/NOTICE.txt"}
        test, release = ({"version": "1.0.0", "holder": "the Sloprano 64 authors", "release": flag}
                         for flag in (False, True))
        license = windows.license_text((windows.REPO / "LICENSE").read_text(encoding="utf-8"), test["holder"])
        notice = (windows.HERE / "NOTICE.txt").read_text(encoding="utf-8")
        self.write("licenses/Sloprano64.txt", license.replace("\n", "\r\n"))
        for settings, text in (test, notice), (release, windows.notice_text(notice, True)):
            self.write("licenses/NOTICE.txt", text.replace("\n", "\r\n"))
            windows.check_licenses(self.folder, files, settings)
        self.write("licenses/NOTICE.txt", notice)
        with self.assertRaisesRegex(windows.Stop, "a release must not hold"):
            windows.check_licenses(self.folder, files, release)
        self.write("licenses/NOTICE.txt", windows.notice_text(notice, True))
        with self.assertRaisesRegex(windows.Stop, "a test package must hold"):
            windows.check_licenses(self.folder, files, test)
        self.write("licenses/NOTICE.txt", notice)
        self.write("licenses/Sloprano64.txt", license.replace(test["holder"], "Ann"))
        with self.assertRaisesRegex(windows.Stop, "does not name the holder"):
            windows.check_licenses(self.folder, files, test)

    def test_the_holder_of_the_repository_license_is_not_in_a_package(self):
        holder = windows.license_holder((windows.REPO / "LICENSE").read_text(encoding="utf-8"))
        settings = {"version": "1.0.0", "holder": "the Sloprano 64 authors", "release": False}
        patterns = windows.holder_patterns(settings)
        self.assertEqual(len(patterns), 1)
        windows.check_machine("good", b"MZ the Sloprano 64 authors", patterns)
        for form in holder.encode(), holder.upper().encode(), b"\1" + holder.encode("utf-16-le"):
            with self.subTest(form=form), self.assertRaisesRegex(windows.Stop, "holder of the repository"):
                windows.check_machine("bad", b"MZ\0" + form + b"\0\0", patterns)
        # UTF-16 big-endian at the very end of a file.
        with self.assertRaisesRegex(windows.Stop, "holder of the repository"):
            windows.check_machine("bad", b"MZ" + holder.encode("utf-16-be"), patterns)
        # The address of the public repository is no exception, in any encoding and whatever follows it.
        for end in "", "/", "/releases", "/caf\u00e9/../../other-repo", "/(\u0420)/../../other-repo", ".git":
            for order in "utf-8", "utf-16-le", "utf-16-be":
                for zeros in b"", b"\0\0\0":
                    data = zeros + f"https://github.com/{holder}/conker-decomp{end}".encode(order) + zeros
                    with self.subTest(data=data), self.assertRaisesRegex(windows.Stop, "holder of the repository"):
                        windows.check_machine("bad", data, patterns)
        self.assertEqual(windows.holder_patterns(dict(settings, holder=holder)), [])


class ThirdPartyList(unittest.TestCase):
    """notice_parts.tsv holds every line of the two package notices. The notices, and the list of the packages' parts in
    THIRD_PARTY.md, must be equal to it, character by character."""

    def setUp(self):
        lines = (PORT / "tests/notice_parts.tsv").read_bytes().decode().split("\n")[:-1]
        self.table = [line.split("\t") for line in lines if not line.startswith("#")][1:]
        self.texts = {name: path.read_bytes().decode() for name, path in (
            ("list", PORT.parent / "THIRD_PARTY.md"), ("windows", PORT / "package/NOTICE.txt"),
            ("linux", PORT / "package/linux/NOTICE.txt"))}

    def compare(self, texts):
        for name in "windows", "linux":
            lines = []
            for part, text, used, rest in (row[1:5] for row in self.table if row[0] == name):
                if text:
                    part = f"- {part}: {text}. " + (f"Used under {used}. " if used else "") + rest
                lines += textwrap.wrap(part, 118, subsequent_indent="  " if text else "", break_on_hyphens=False,
                                       break_long_words=False) or [""]
            # A test package keeps this line and a release does not (check_licenses).
            self.assertEqual(texts[name].replace(windows.TEST_LINE + "\n", "", 1), "\n".join(lines) + "\n")
        rows = texts["list"].split("| Part of a package | Licence |\n")[1].split("\n\n")[0].split("\n")[1:]
        self.assertEqual(sorted(rows), sorted({f"| {part} | {text}" + (f". Used under {used}" if used else "") + " |"
                                               for _, _, text, used, _, part in self.table if part}))
        # Only our own code has no row in the list.
        self.assertEqual({row[1].split(",")[0] for row in self.table if row[2] and not row[5]}, {"Sloprano 64"})

    def test_the_notices_and_the_list_are_the_table(self):
        self.compare(self.texts)

    def test_another_license_stops(self):
        for name, old, new in (("windows", "re-spirv 5d6b756ee627: MIT", "re-spirv 5d6b756ee627: MIT and `MPL-2.0`"),
                               ("windows", "this project: MIT. plume", "this project: MPL-2.0. plume"),
                               ("windows", "Used under MIT", "Used under Apache 2.0"), ("linux", "Used under MIT", "Used under Apache 2.0"),
                               ("windows", " with LLVM exceptions", ""), ("linux", " with the GCC Runtime Library Exception", ""),
                               ("linux", "volk.txt\n", "volk.txt\n- Newlib 1.0: MIT. newlib.txt\n"), ("linux", "HPND-sell-variant", "HPND"),
                               ("list", "| xxHash | BSD 2-clause", "| xxHash | BSD 2-clause and `MPL-2.0`"),
                               ("list", "Used under MIT", "Used under Apache 2.0"), ("list", "| volk | MIT |\n", "")):
            self.assertEqual(self.texts[name].count(old), 1, old)
            with self.subTest(name=name, new=new), self.assertRaises(AssertionError):
                self.compare({**self.texts, name: self.texts[name].replace(old, new)})
        # A new line of any form.
        for name in "windows", "linux":
            for new in ("\tAlso licensed under MPL-2.0.", " Also licensed under MPL-2.0.", " - Newlib 1.0: MIT. newlib.txt",
                        "  Also licensed under MPL-2.0.", "* Newlib 1.0: MIT. newlib.txt", "", "MPL-2.0"):
                with self.subTest(name=name, new=new), self.assertRaises(AssertionError):
                    self.compare({**self.texts, name: self.texts[name].replace("re-spirv.txt\n", f"re-spirv.txt\n{new}\n")})
            with self.subTest(name=name), self.assertRaises(AssertionError):
                self.compare({**self.texts, name: self.texts[name].replace("- volk ", "-  volk ")})


class SunNotice(Folder):
    """licenses/SDL2-libm-Sun.txt is in the package exactly when a link map holds an object of SDL's libm."""

    def setUp(self):
        super().setUp()
        self.files = {"program/sloprano64.exe": "port/build/launcher-windows/play/sloprano64.exe",
                      "program/presenter.exe": "port/build/front/windows/presenter.exe",
                      windows.SUN: "port/package/licenses/SDL2-libm-Sun.txt"}
        self.write("port/package/licenses/SDL2-libm-Sun.txt", NOTICE)
        self.write(windows.SUN, NOTICE.replace("\n", "\r\n"))  # the package's copy
        for name in "e_exp", "k_sin":
            self.write(f"{windows.SDL}/src/libm/{name}.c", SOURCE)
        for name, source in self.files.items():
            if name.endswith(".exe"):  # The built program and its copy in the package.
                self.write(source, b"MZ " + name.encode())
                self.write(name, b"MZ " + name.encode())
        self.map("presenter.exe", "00001000 00000010 16 CMakeFiles/presenter.dir/main.cpp.obj:(.text)\n")

    def map(self, program, text):
        """The map of a program and its stamp, as maps.sh writes them."""
        path = self.write(windows.MAPS[program], text)
        built = self.folder / next(s for n, s in self.files.items() if n.endswith("/" + program))
        self.write(f"{windows.MAPS[program]}.sha256",
                   "".join(hashlib.sha256(f.read_bytes()).hexdigest() + "\n" for f in (built, path)))
        return path

    def check(self, files=None):
        with patch("sys.stdout", io.StringIO()):
            return windows.check_sun(self.folder, files or self.files, self.folder)

    def test_the_notice_file_is_the_sdl_text(self):
        self.assertEqual((windows.HERE / "licenses/SDL2-libm-Sun.txt").read_text(encoding="utf-8"), NOTICE)
        # SDL2.dll held SDL's libm. The static SDL of sloprano64.exe, the presenter and conker-gpu.dll takes none of
        # it (their link maps, maps.sh), so the package names the notice no more. check_sun stops if a map holds it.
        self.assertNotIn(windows.SUN, windows.read_list())

    def test_a_program_with_libm_needs_the_notice(self):
        self.map("sloprano64.exe", "0003c640 0000020a 16 /x/prefix/lib/libSDL2.a(e_exp.c.obj):(.text)\n"
                                   "0003c940 0000020a 16 /x/prefix/lib/libSDL2.a(k_sin.c.obj):(.rdata)\n"
                                   "0003d000 00000010 16 lib64_libmingwex_a-s_floor.o:(.text)\n")
        self.assertEqual(self.check(), {"sloprano64.exe": ["e_exp", "k_sin"]})
        files = {name: source for name, source in self.files.items() if name != windows.SUN}
        with self.assertRaisesRegex(windows.Stop, r"\['sloprano64.exe'\], so the list must name"):
            self.check(files)

    def test_the_libm_of_a_build_of_sdl_counts_too(self):
        self.map("sloprano64.exe", "00001000 00000010 16 CMakeFiles/sloprano64.dir/main.cpp.obj:(.text)\n")
        self.map("presenter.exe", "0003c640 0000020a 16 CMakeFiles/SDL2.dir/src/libm/e_exp.c.obj:(.text)\n")
        self.assertEqual(self.check(), {"presenter.exe": ["e_exp"]})

    def test_without_libm_the_notice_is_not_in_the_list(self):
        self.map("sloprano64.exe", "00001000 00000010 16 lib64_libmingwex_a-e_exp.o:(.text)\n")  # mingw's, not SDL's
        with self.assertRaisesRegex(windows.Stop, "none, so the list must not name"):
            self.check()
        self.assertEqual(self.check({k: v for k, v in self.files.items() if k != windows.SUN}), {})

    LIBM = "0003c640 0000020a 16 /x/prefix/lib/libSDL2.a(e_exp.c.obj):(.text)\n"
    NOT_ITS_MAP = "sloprano64.exe.map is missing or is not the map of this sloprano64.exe. Run port/package/maps.sh"

    def test_a_missing_map_or_the_map_of_another_program_stops(self):
        with self.assertRaisesRegex(windows.Stop, self.NOT_ITS_MAP):
            self.check()
        path = self.map("sloprano64.exe", self.LIBM)
        self.assertEqual(self.check(), {"sloprano64.exe": ["e_exp"]})
        # Another program in the package, even one that is older than the map. One byte differs, and the
        # built program is still the one of the map.
        for program in "sloprano64.exe", "presenter.exe":
            with self.subTest(program):
                packaged = self.folder / "program" / program
                right = packaged.read_bytes()
                packaged.write_bytes(right[:-1] + b"X")
                os.utime(packaged, (1e9, 1e9))
                with self.assertRaisesRegex(windows.Stop, f"{program}.map is missing or is not the map of this"):
                    self.check()
                packaged.write_bytes(right)
        self.assertEqual(self.check(), {"sloprano64.exe": ["e_exp"]})
        # Another map beside the stamp, and a map without a stamp.
        path = self.map("sloprano64.exe", self.LIBM)
        path.write_text("00001000 00000010 16 CMakeFiles/sloprano64.dir/main.cpp.obj:(.text)\n")
        with self.assertRaisesRegex(windows.Stop, self.NOT_ITS_MAP):
            self.check()
        self.map("sloprano64.exe", self.LIBM).with_name("sloprano64.exe.map.sha256").unlink()
        with self.assertRaisesRegex(windows.Stop, self.NOT_ITS_MAP):
            self.check()

    def test_the_map_that_passed_is_the_map_that_is_searched(self):
        """Another run of maps.sh replaces the map after the check of its hash. The search must not read the
        new map, which has no libm."""
        path = self.map("sloprano64.exe", self.LIBM)
        read = Path.read_bytes

        def read_and_replace(file):
            data = read(file)
            if file == path:
                path.write_text("00001000 00000010 16 CMakeFiles/sloprano64.dir/main.cpp.obj:(.text)\n")
            return data
        with patch.object(Path, "read_bytes", read_and_replace):
            self.assertEqual(self.check(), {"sloprano64.exe": ["e_exp"]})

    def test_the_map_of_an_equal_later_link_stays_good(self):
        """The launcher step links sloprano64.exe again after maps.sh. The links are equal, so the map stays right."""
        path = self.map("sloprano64.exe", self.LIBM)
        os.utime(path, (1e9, 1e9))
        os.utime(self.folder / "port/build/launcher-windows/play/sloprano64.exe", (2e9, 2e9))
        self.assertEqual(self.check(), {"sloprano64.exe": ["e_exp"]})

    def test_an_old_map_of_a_game_program_stops(self):
        """A game program's own link writes its map, just before the program."""
        built, mapfile, _ = windows.release_paths("program/conker.exe")
        files = {"program/conker.exe": windows.release_paths("program/conker.exe")[2]}
        program, path = self.write(built, b"MZ"), self.write(mapfile, "")
        os.utime(program, (1e9, 1e9))
        os.utime(path, (1e9 - 3, 1e9 - 3))
        self.assertEqual(self.check(files), {})
        os.utime(path, (1e9 - 60, 1e9 - 60))
        with self.assertRaisesRegex(windows.Stop, "conker.map is missing or older than conker.exe"):
            self.check(files)

    def test_a_source_without_the_notice_stops(self):
        self.map("sloprano64.exe", "0003c640 0000020a 16 /x/prefix/lib/libSDL2.a(e_log.c.obj):(.text)\n")
        with self.assertRaisesRegex(windows.Stop, "e_log.c is missing or has no notice"):
            self.check()
        self.write(f"{windows.SDL}/src/libm/e_log.c", "/* no notice */\nint x;\n")
        with self.assertRaisesRegex(windows.Stop, "e_log.c is missing or has no notice"):
            self.check()
        self.write(f"{windows.SDL}/src/libm/e_log.c", SOURCE.replace("is preserved", "is kept"))
        with self.assertRaisesRegex(windows.Stop, "of the package does not hold the whole notice of .*e_log.c"):
            self.check()

    def test_the_package_must_hold_the_whole_notice(self):
        self.map("sloprano64.exe", "0003c640 0000020a 16 /x/prefix/lib/libSDL2.a(e_exp.c.obj):(.text)\n")
        self.assertEqual(self.check(), {"sloprano64.exe": ["e_exp"]})
        for text in "", NOTICE.replace("is preserved.", ""), "Copyright (C) 1993 by Sun Microsystems, Inc.":
            self.write(windows.SUN, text)
            with self.subTest(text), self.assertRaisesRegex(windows.Stop, "does not hold the whole notice"):
                self.check()
        # The repository copy does not count: only the package's file.
        self.write("port/package/licenses/SDL2-libm-Sun.txt", NOTICE)
        with self.assertRaisesRegex(windows.Stop, "does not hold the whole notice"):
            self.check()

    def test_a_program_without_a_known_map_stops(self):
        self.write("port/build/new.exe", b"MZ")
        with self.assertRaisesRegex(windows.Stop, "knows no link map"):
            self.check(dict(self.files, **{"program/new.exe": "port/build/new.exe"}))


class WineEnvironment(unittest.TestCase):
    """The start tests of the single .exe under Wine (wine_test.py)."""

    def test_a_start_gets_no_variable_of_the_caller(self):
        """CONKER_NATIVE, for example, names another game than the packaged one. Only the places of Wine come from
        the container."""
        names = ("CONKER_PLAY", "CONKER_NATIVE", "CONKER_NATIVE_RT64", "CONKER_RT64", "CONKER_ROM", "PORT_REALTIME",
                 "SLOPRANO64_TEST", "SLOPRANO64_FOLDER", "LD_PRELOAD", "DISPLAY", "WINEDEBUG", "WINEPATH", "A_NEW_NAME")
        places = {"HOME": "/tmp", "WINEPREFIX": "/the prefix"}
        with patch.dict(os.environ, {**dict.fromkeys(names, "/nowhere"), **places}):
            found = wine_test.wine_env(SLOPRANO64_TEST="the script")
        self.assertEqual(found, {
            **places, "PATH": wine_test.PATH, "WINEARCH": "win64", "WINEDEBUG": "-all", "LC_ALL": "C.UTF-8",
            "SDL_VIDEODRIVER": "dummy", "SDL_AUDIODRIVER": "dummy",
            "WINEDLLOVERRIDES": "winedbg.exe=d;mscoree=;mshtml=", "SLOPRANO64_TEST": "the script"})


class NoPython(unittest.TestCase):
    """The package holds no Python and no SDL2.dll: the native launcher took their place."""

    def test_the_list_has_none(self):
        files = windows.read_list()
        windows.check_no_python(files)
        self.assertEqual(files["program/sloprano64.exe"], "port/build/launcher-windows/play/sloprano64.exe")

    def test_a_file_of_python_or_sdl2_dll_stops(self):
        base = {"program/sloprano64.exe": "port/build/launcher-windows/play/sloprano64.exe"}
        for name, source in (("program/python.exe", "python:python.exe"), ("program/x.dll", "python:x.dll"),
                             ("program/start.py", "port/package/start.py"), ("program/play", "port/tools/play"),
                             ("program/_ctypes.PYD", "port/build/_ctypes.pyd"), ("program/python312._pth", "x"),
                             ("program/SDL2.dll", "port/build/front/windows/SDL2.dll"), ("program/a/b.pyc", "x")):
            with self.subTest(name), self.assertRaisesRegex(windows.Stop, "must hold no Python and no SDL2.dll"):
                windows.check_no_python(dict(base, **{name: source}))
        # A renamed source counts too: a Python file of the repository under another name.
        for name, source in (("program/helper.txt", "port/package/start.py"), ("program/helper.txt", "port/tools/play"),
                             ("program/x.dll", "port/build/front/windows/SDL2.dll")):
            with self.subTest(source), self.assertRaisesRegex(windows.Stop, "must hold no Python and no SDL2.dll"):
                windows.check_no_python(dict(base, **{name: source}))
        windows.check_no_python(dict(base, **{"program/display.txt": "x", "program/player.dll": "x",
                                               "licenses/Sloprano64-third-party.md": "THIRD_PARTY.md"}))


class ReleaseSearch(Folder):
    """A package searches with overlaps (romequal.release_index): a run that starts inside another run is found too.
    A test package uses this release search too, since the packages ship the release programs of
    the ROM table tool."""

    def check(self, release):
        sources, data = overlapping(32)
        self.write("program/a.exe", b"MZ" + data)
        files = {"program/a.exe": "port/build/a.exe"}
        settings = {"version": "1.0.0", "holder": "the Sloprano 64 authors", "release": release}
        fake = fake_game_index(sources)
        with patch.object(romequal, "game_index", fake), patch.object(windows, "game_index", fake), \
                patch.object(windows, "check_names"), \
                patch.object(windows, "check_licenses"), patch.object(windows, "check_sun"), \
                patch.object(windows, "check_link_time"), \
                patch.object(windows, "machine_patterns_here", return_value=[]), \
                patch.object(windows, "holder_patterns", return_value=[]), \
                patch.object(windows, "read_tables", return_value=set()), patch("sys.stdout", io.StringIO()):
            return windows.check(self.folder, files, types.SimpleNamespace(rom=None, extracted=None), settings)

    def test_a_release_finds_a_run_inside_another_run(self):
        with self.assertRaisesRegex(windows.Stop, r"program/a.exe: 63 bytes at 50 are bytes of game/rzip/data/0000.bin "
                                                  r"at 0x20, and known-tables.tsv does not list them at this place in "
                                                  r"an owner row"):
            self.check(release=True)

    def test_a_test_package_uses_the_release_search_too(self):
        with self.assertRaisesRegex(windows.Stop, r"program/a.exe: 63 bytes at 50 are bytes of game/rzip/data/0000.bin "
                                                  r"at 0x20, and known-tables.tsv does not list them \(port/package/"
                                                  r"tables.py\)"):
            self.check(release=False)

    def test_the_release_index(self):
        fake = fake_game_index([])
        with patch.object(romequal, "game_index", fake):
            self.assertIsInstance(romequal.release_index(None, None), romequal.ProgramIndex)


class Maps(Folder):
    """maps.sh in a made-up build tree. ninja, the linker and cmp are small scripts."""

    PROGRAMS = {"conker-gpu.dll": "rt64/obj", "presenter.exe": "front/windows",
                "sloprano64.exe": "launcher-windows/play"}

    def setUp(self):
        super().setUp()
        self.folder = self.folder / "a folder"  # The paths of a link can hold a space.
        self.build = self.folder / "port/build"
        self.script = self.write("port/package/maps.sh", (PORT / "package/maps.sh").read_bytes())
        # The linker writes the version of the sources into the program and into the map.
        self.tool("ld", 'for a in "$@"; do case $a in -Wl,-Map=*) map=${a#-Wl,-Map=};; esac; done\n'
                        'echo "program $(cat "$SOURCES")" > "$2"; echo "map $(cat "$SOURCES")" > "$map"')
        self.tool("ninja", 'echo ": && ld -o $3 main.obj && :"')
        self.tool("cmp", '/usr/bin/env -i "$(command -v diff)" -q "$1" "$2" >/dev/null || exit 1\n'
                         'if [ -e "$MEANWHILE" ]; then\n'
                         '  mv "$MEANWHILE" "$MEANWHILE.once"; bash "$MEANWHILE.once" >&2\nfi')
        self.sources = self.write("sources", "A")
        for name, folder in self.PROGRAMS.items():
            self.write(f"port/build/{folder}/build.ninja", "")
        (self.build / "rt64/conker-gpu.dll").symlink_to("obj/conker-gpu.dll")
        self.built("A")

    def tool(self, name, text):
        self.write(f"bin/{name}", f"#!/bin/bash\n{text}\n").chmod(0o755)

    def built(self, version):
        self.sources.write_text(version)
        for name, folder in self.PROGRAMS.items():
            self.write(f"port/build/{folder}/{name}", f"program {version}\n")

    def run_maps(self, **env):
        return subprocess.run(["bash", self.script], capture_output=True, text=True, timeout=60, env={
            **os.environ, "PATH": f"{self.folder}/bin:{os.environ['PATH']}", "SOURCES": str(self.sources), **env})

    def test_each_map_and_its_stamp_belong_to_the_program(self):
        done = self.run_maps()
        self.assertEqual(done.returncode, 0, done.stderr)
        for name in self.PROGRAMS:
            self.fits(name)
        # Nothing else stays, except the lock.
        self.assertEqual({p.name for p in (self.build / "package-maps").iterdir()} - {"lock"},
                         {n + end for n in self.PROGRAMS for end in (".map", ".map.sha256")})

    def fits(self, name):
        """The published map and its stamp belong to the program that is in the build folder now."""
        program = (self.build / self.PROGRAMS[name] / name).read_bytes()
        path = self.build / "package-maps" / f"{name}.map"
        self.assertEqual(path.with_name(path.name + ".sha256").read_text().split(),
                         [hashlib.sha256(data).hexdigest() for data in (program, path.read_bytes())], name)
        self.assertEqual(path.read_text().split()[1], program.decode().split()[1], name)
        self.assertIsNotNone(windows.map_of(path, program))

    def test_a_link_that_differs_stops_and_keeps_the_map(self):
        self.assertEqual(self.run_maps().returncode, 0)
        self.sources.write_text("B")  # The programs are not built again: their maps are still right.
        done = self.run_maps()
        self.assertEqual(done.returncode, 1)
        self.assertIn("conker-gpu.dll: the new link differs from the built file", done.stderr)
        for name in self.PROGRAMS:
            self.fits(name)

    def test_a_program_that_changes_during_the_run_stops_and_keeps_the_map(self):
        """A build replaces the program after the comparison. The map of the old link must not be published."""
        self.built("B")
        self.assertEqual(self.run_maps().returncode, 0)
        self.built("A")
        other = self.write("meanwhile.sh", self.build_b())
        done = self.run_maps(MEANWHILE=str(other))
        self.assertEqual(done.returncode, 1)
        self.assertIn("conker-gpu.dll: another build replaced it during this run", done.stderr)
        for name in self.PROGRAMS:
            self.fits(name)

    def test_a_program_that_changes_during_the_move_stops(self):
        """A build replaces the program after the last comparison, so the map is already old when it is in
        place. The script must not end with "map written". windows.py refuses that map, and a second run repairs it."""
        other = self.write("meanwhile.sh", self.build_b())
        self.tool("mv", f'{shutil.which("mv")} "$@" || exit\n'
                        'if [[ ${@: -1} == *.map.sha256 && -e $MOVING ]]; then bash "$MOVING"; rm "$MOVING"; fi')
        done = self.run_maps(MOVING=str(other))
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertIn("conker-gpu.dll: another build replaced it during this run", done.stderr)
        self.assertNotIn("map written", done.stdout)
        name = "conker-gpu.dll"
        self.assertIsNone(windows.map_of(self.build / "package-maps" / f"{name}.map",
                                         (self.build / self.PROGRAMS[name] / name).read_bytes()))
        self.assertEqual(self.run_maps(MOVING="/none").returncode, 0)
        for name in self.PROGRAMS:
            self.fits(name)

    def test_two_runs_at_once_leave_the_maps_of_the_last_build(self):
        """Between the comparison and the stamp of build A, build B replaces the programs and starts maps.sh.
        The older run must not publish its map over the newer one."""
        end = self.folder / "end"
        other = self.write("meanwhile.sh", self.build_b() +
                           f'(bash "{self.script}"; echo $? > "{end}.part"; mv "{end}.part" "{end}") '
                           f'> "{self.folder}/log" 2>&1 < /dev/null 9>&- &\nsleep 1\n')
        self.run_maps(MEANWHILE=str(other))
        for _ in range(600):
            if end.exists():
                break
            time.sleep(0.05)
        self.assertTrue(end.exists(), "the second run of maps.sh did not end")
        self.assertEqual(end.read_text(), "0\n", (self.folder / "log").read_text())
        for name in self.PROGRAMS:
            with self.subTest(name):
                self.fits(name)

    def build_b(self):
        return 'echo B > "$SOURCES"\n' + "".join(
            f'echo "program B" > "{self.build / folder / name}"\n' for name, folder in self.PROGRAMS.items())


def timed_pe(link=0, debug=0, size=28):
    """A PE file whose COFF header and one debug directory entry hold these link times. size: of the directory."""
    out = bytearray(tiny_pe(bytes(28)))
    struct.pack_into("<I", out, 0x48, link)
    struct.pack_into("<H", out, 0x58, 0x20B)
    struct.pack_into("<I", out, 0x58 + 108, 16)  # the number of data directories
    struct.pack_into("<II", out, 0x58 + 112 + 8 * 6, 0x2000, size)  # the debug directory
    struct.pack_into("<I", out, 0x404, debug)
    return bytes(out)


class LinkTime(unittest.TestCase):
    """A Windows program of the package holds no link time, so two builds of one commit give the same bytes."""

    def test_a_program_without_a_link_time_passes(self):
        windows.check_link_time("program/a.exe", timed_pe())

    def test_a_link_time_in_either_place_stops(self):
        for times in {"link": 1}, {"debug": 1}:
            with self.subTest(times), self.assertRaisesRegex(windows.Stop, "program/a.exe: holds a link time"):
                windows.check_link_time("program/a.exe", timed_pe(**times))

    def test_a_part_of_a_debug_entry_stops(self):
        """A directory of 27 bytes has no whole entry, so its link time was not read."""
        for size in 1, 27, 29:
            with self.subTest(size), self.assertRaisesRegex(windows.Stop, f"debug directory of {size} bytes"):
                windows.check_link_time("program/a.exe", timed_pe(debug=1, size=size))

    def test_a_debug_directory_outside_its_section_or_the_file_stops(self):
        """Only the place of the time was read, so a file that ends inside the entry passed."""
        whole = timed_pe()
        two = timed_pe(size=56) + bytes(28)  # The section is 28 bytes long.
        for data in whole[:-20], whole[:-1], two:
            with self.subTest(len(data)), self.assertRaisesRegex(windows.Stop, "debug directory is not inside"):
                windows.check_link_time("program/a.exe", data)

    def test_a_file_that_is_not_a_program_stops(self):
        for data in b"", b"MZ" + bytes(10), b"MZ" + bytes(200):
            with self.subTest(data), self.assertRaisesRegex(windows.Stop, "program/a.exe: not a Windows program"):
                windows.check_link_time("program/a.exe", data)

    def test_the_package_check_reads_each_program(self):
        """Without its call in check(), a package with a link time passed."""
        with tempfile.TemporaryDirectory() as folder:
            files = {"a.txt": "a", "program/a.exe": "b", "program/b.dll": "c"}
            for bad in "program/a.exe", "program/b.dll":
                Path(folder, "program").mkdir(exist_ok=True)
                Path(folder, "a.txt").write_text("text")
                for name in "program/a.exe", "program/b.dll":
                    Path(folder, name).write_bytes(timed_pe(link=name == bad))
                with self.subTest(bad), self.assertRaisesRegex(windows.Stop, f"{bad}: holds a link time"), \
                        patch.object(windows, "check_licenses", side_effect=AssertionError("no link time was found")):
                    windows.check(Path(folder), files, None, {"release": False})

    def test_the_check_of_the_exe_reads_its_link_time(self):
        """The same for check_exe(), which checks the single .exe."""
        payload = b"the payload"
        digest = hashlib.sha256(payload).hexdigest().encode("utf-16-le")
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder, "Sloprano64.exe")
            program.write_bytes(timed_pe(link=1) + digest)
            with patch.object(windows.single_exe, "read_resource", return_value=payload), \
                    patch.object(windows.single_exe, "read_payload", return_value=[]), \
                    patch.object(windows.single_exe, "package_files", return_value=[]), \
                    patch.object(windows.single_exe, "without_payload", return_value=b""), \
                    patch.object(windows, "check_icon"), \
                    patch.object(windows, "check_machine", side_effect=AssertionError("no link time was found")), \
                    self.assertRaisesRegex(windows.Stop, "Sloprano64.exe: holds a link time"):
                windows.check_exe(program, Path(folder), {}, None, {"holder": "a holder"})

    def test_the_toolchain_and_the_start_program_link_without_it(self):
        for path in "toolchain/windows/x86_64-w64-mingw32.cmake", "package/single_exe.py":
            with self.subTest(path):
                self.assertIn("-Wl,--no-insert-timestamp", (PORT / path).read_text(encoding="utf-8"))


def tiny_pe(rdata):
    """A PE file with one section .rdata at RVA 0x2000 and file offset 0x400, as tables.sections reads it."""
    out = bytearray(0x400)
    out[0:2] = b"MZ"
    struct.pack_into("<I", out, 0x3C, 0x40)
    out[0x40:0x44] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", out, 0x44, 0x8664, 1, 0, 0, 0, 240, 0x22)
    struct.pack_into("<8sIIII", out, 0x58 + 240, b".rdata", len(rdata), 0x2000, len(rdata), 0x400)
    return bytes(out) + rdata


class TablesMain(Folder):
    """tables.py main() on made-up programs and maps: the marks of the list."""

    PROGRAMS = {"conker.exe": "port/build/win-clang-release-64-rt/conker-release.exe",
                "conker-play.exe": "port/build/rt64/game-windows-rt/conker-play-release.exe",
                "presenter.exe": "port/build/front/windows/presenter.exe"}

    def setUp(self):
        super().setUp()
        import tables
        self.tables = tables
        self.sources, data = overlapping(32)
        # .rdata: the overlapping copies at 0x10, then 0xFF bytes, then a copy of 136 bytes of TABLE at 0x200.
        rdata = bytearray(b"\xff" * 0x400)
        rdata[0x10:0x10 + len(data)] = data
        rdata[0x200:0x288] = TABLE[:136]
        self.rdata = bytes(rdata)
        self.sources.append(("game/rzip/code/0001.bin", TABLE))
        subprocess.run(["git", "init", "-q", self.folder], check=True)
        self.write("conker/src/x.c", "int x;\n")
        subprocess.run(["git", "-C", self.folder, "add", "conker/src/x.c"], check=True)
        self.run_sha = romequal.short(TABLE[:136])
        # The release search (always, also for a test package) finds the run inside the overlap too.
        self.over_sha = romequal.short(self.rdata[0x10 + 48:0x10 + 48 + 63])
        self.more = ()  # more symbols of the map: (offset in .rdata, name)
        self.release(False)

    def release(self, flag):
        self.write("release.ini", f"[package]\nversion = 1.0.0\nholder = a\nrelease = {str(flag).lower()}\n"
                   + "release_version = 1.0.0\n" * flag)

    def program(self, name, path, table="gTable"):
        self.write(path, tiny_pe(self.rdata))
        chunk = "00002000 00000400    16 CMakeFiles/conker.dir/conker/src/x.c.obj:(.rdata)\n"
        symbols = "".join(f"{0x2000 + o:08x} 00000000     0                 {n}\n"
                          for o, n in ((0x10, "gOver"), (0x200, table)) + self.more)
        path = self.write(windows.MAPS[name], chunk + symbols)
        if name == "presenter.exe":  # maps.sh records the program and the map
            self.stamp(path, tiny_pe(self.rdata))

    def stamp(self, path, program):
        hashes = [hashlib.sha256(data).hexdigest() for data in (program, path.read_bytes())]
        self.write(path.relative_to(self.folder).as_posix() + ".sha256", "\n".join(hashes) + "\n")

    def main(self, programs=("conker.exe",), tables=None, change=None):
        for name in programs:
            self.program(name, self.PROGRAMS[name], (tables or {}).get(name, "gTable"))
        if change:
            change()
        fake = fake_game_index(self.sources)
        out = self.folder / "out.tsv"
        argv = ["tables.py", "--rom", "rom", "--extracted", "x", "--out", str(out)]
        with patch.object(self.tables, "PROGRAMS", {n: self.PROGRAMS[n] for n in programs}), \
                patch.object(windows, "REPO", self.folder), patch.object(romequal, "game_index", fake), \
                patch.object(windows, "game_index", fake), patch.object(romequal, "TABLES", self.folder / "list.tsv"), \
                patch.object(romequal, "RELEASE", self.folder / "release.ini"), patch("sys.argv", argv), \
                patch("sys.stderr", io.StringIO()):
            self.tables.main()
        return [line for line in out.read_text().splitlines() if not line.startswith("#")]

    def row(self, programs, mark, sha=None, size=136, name="gTable"):
        owner = "\t0x400\tthe proof" if mark == "owner" else ""  # An owner row's places and proof
        return f"{sha or self.run_sha}\t{size}\ttable\t{name}\tconker/src/x.c\t{programs}\t{mark}{owner}"

    def rows(self, programs, mark):
        """The rows of both runs: the run of gTable and the run inside the overlap (gOver)."""
        return [self.row(programs, mark, sha=self.over_sha, size=63, name="gOver"), self.row(programs, mark)]

    def test_main_keeps_the_marks_in_place(self):
        for mark in "owner", "test":
            with self.subTest(mark):
                self.write("list.tsv", "# a list\n" + "\n".join(self.rows("conker.exe", mark)) + "\n")
                self.assertEqual(self.main(), self.rows("conker.exe", mark))

    def test_rows_of_python_files_and_owner_fields_stay(self):
        """tables.py does not search the files of Python: their rows stay as they are. An owner row keeps its places
        and its proof."""
        python = ["0123456789ab\t93\ttable\t(no name)\tlibrary: python\tpython312.dll\towner\t0x4ec3c7\tpinned",
                  "0123456789ab\t93\ttable\t(no name)\tlibrary: python\tsqlite3.dll\ttest"]
        self.write("list.tsv", "\n".join(self.rows("conker.exe", "owner") + python) + "\n")
        self.assertEqual(self.main(), self.rows("conker.exe", "owner") + python)

    def test_an_owner_mark_belongs_to_its_programs(self):
        """A program that newly holds the run of an owner row gets a test row of its own."""
        self.write("list.tsv", self.row("conker.exe", "owner") + "\n")
        self.assertEqual(self.main(("conker.exe", "conker-play.exe")),
                         [self.row("conker.exe,conker-play.exe", "test", sha=self.over_sha, size=63, name="gOver"),
                          self.row("conker.exe", "owner"), self.row("conker-play.exe", "test")])

    def test_programs_whose_maps_name_other_variables(self):
        """Each program's row names the variable of its own map: an owner row of gPlayTable stays."""
        rows = [self.row("conker-play.exe", "owner", name="gPlayTable"), self.row("conker.exe", "owner")]
        self.write("list.tsv", "\n".join(rows) + "\n")
        over = self.row("conker.exe,conker-play.exe", "test", sha=self.over_sha, size=63, name="gOver")
        self.assertEqual(self.main(("conker.exe", "conker-play.exe"), {"conker-play.exe": "gPlayTable"}), [over] + rows)

    def test_a_map_of_maps_sh_must_belong_to_the_program(self):
        """A map of another build names other variables. maps.sh records the SHA-256 of the program and of the
        map. tables.py stops if one is not the recorded one, or if there is no record."""
        self.write("list.tsv", self.row("presenter.exe", "test") + "\n")
        self.assertEqual(self.main(("presenter.exe",)), self.rows("presenter.exe", "test"))
        (self.folder / "out.tsv").unlink()
        path = self.folder / windows.MAPS["presenter.exe"]

        def other_map():
            path.write_text(path.read_text().replace("gTable", "gOther"))

        for change in (other_map, lambda: self.stamp(path, b"another program"),
                       path.with_name(path.name + ".sha256").unlink, path.unlink):
            with self.subTest(change), self.assertRaisesRegex(windows.Stop, "presenter.exe.map is missing or is not the "
                                                                            "map of this presenter.exe"):
                self.main(("presenter.exe",), change=change)
            self.assertFalse((self.folder / "out.tsv").exists())

    def test_a_program_that_changes_before_its_map_is_read_stops(self):
        """A build and maps.sh replace the program, its map and the record after tables.py read the program.
        The new map must not name the variables of the old bytes."""
        self.write("list.tsv", self.row("presenter.exe", "test") + "\n")
        path = self.folder / windows.MAPS["presenter.exe"]
        map_text = self.tables.map_text

        def late(*args):
            other = tiny_pe(self.rdata[:-1] + b"\0")
            self.write(self.PROGRAMS["presenter.exe"], other)
            path.write_text(path.read_text().replace("gTable", "gOther"))
            self.stamp(path, other)
            return map_text(*args)

        with patch.object(self.tables, "map_text", late), \
                self.assertRaisesRegex(windows.Stop, "is not the map of this presenter.exe"):
            self.main(("presenter.exe",))
        self.assertFalse((self.folder / "out.tsv").exists())

    def test_a_run_at_two_places_of_one_program(self):
        """A program names a run by its first place: a second place under another name adds no row."""
        rdata = bytearray(self.rdata)
        rdata[0x300:0x388] = TABLE[:136]
        self.rdata, self.more = bytes(rdata), ((0x300, "gSecond"),)
        self.write("list.tsv", self.row("conker.exe", "test") + "\n")
        self.assertEqual(self.main(), self.rows("conker.exe", "test"))

    def test_a_missing_or_empty_list_stops(self):
        """Without the list the marks are unknown."""
        with self.assertRaisesRegex(windows.Stop, "list.tsv is missing or has no rows"):
            self.main()
        self.write("list.tsv", "# only a comment\n")
        with self.assertRaisesRegex(windows.Stop, "list.tsv is missing or has no rows"):
            self.main()
        self.assertFalse((self.folder / "out.tsv").exists())

    def test_a_list_without_rows_that_tables_wrote_is_whole(self):
        """No program holds a run, so the list has no rows. Its first line shows that tables.py
        wrote it, so no mark is lost. A new run gets a test row, and a release accepts no run."""
        path = self.write("list.tsv", romequal.HEADER + "\n# more\n")
        self.assertEqual(romequal.marks(path), {})
        self.assertEqual(romequal.read_tables(path, release=True), set())
        self.assertEqual({row.split("\t")[6] for row in self.main()}, {"test"})
        self.assertTrue((self.folder / "out.tsv").read_text().startswith(romequal.HEADER + "\n"))
        self.assertTrue(romequal.TABLES.read_text().startswith(romequal.HEADER + "\n"))

    def test_a_dropped_owner_mark_stops(self):
        """A run of an owner row that no program holds any more: only a maintainer removes the row."""
        self.write("list.tsv", self.row("conker.exe", "owner") + "\n" +
                   self.row("conker.exe", "owner", sha="0123456789ab", size=99) + "\n")
        with self.assertRaisesRegex(windows.Stop, r"drops these runs of owner rows .*\('0123456789ab', 99, "
                                                  r"'conker.exe'\)"):
            self.main()
        self.assertFalse((self.folder / "out.tsv").exists())
        self.write("list.tsv", self.row("conker.exe", "owner") + "\n" + self.row("conker-play.exe", "owner") + "\n")
        with self.assertRaisesRegex(windows.Stop, "'conker-play.exe'"):
            self.main()

    def test_both_settings_list_a_run_inside_another_run(self):
        """tables.py uses the release search, for a test package too."""
        self.write("list.tsv", self.row("conker.exe", "test") + "\n")
        for release in False, True:
            with self.subTest(release=release):
                self.release(release)
                self.assertEqual(self.main(), self.rows("conker.exe", "test"))

    def test_the_list_keeps_its_mode(self):
        """mkstemp makes a file 0600; the list keeps the mode of the old one, else 0644."""
        path = self.write("known-tables.tsv", "old\n")
        for mode in 0o644, 0o664:
            path.chmod(mode)
            with patch("sys.stderr", io.StringIO()):
                self.tables.write_list(path, "new\n")
            self.assertEqual(stat.S_IMODE(path.stat().st_mode), mode)
        path.unlink()
        with patch("sys.stderr", io.StringIO()):
            self.tables.write_list(path, "new\n")
        self.assertEqual(stat.S_IMODE(path.stat().st_mode), 0o644)


class AllowList(Folder):
    def rows(self, *marks):
        """A test row of a.exe and b.exe, or an owner row of a.exe at 0x10 and 0x40."""
        return "# comment\n" + "".join(
            f"{i:012x}\t{100 + i}\ttable\tgX\tconker/src/x.c\t" +
            ("a.exe\towner\t0x10,0x40\tbuilt from source\n" if mark == "owner" else f"a.exe,b.exe\t{mark}\n")
            for i, mark in enumerate(marks))

    def test_the_committed_list(self):
        """No program holds a ROM-equal run, so a release accepts none. The first line stays:
        without it, every reader of the marks stops."""
        self.assertEqual(romequal.read_rows(), [])
        self.assertEqual(romequal.marks(), {})
        self.assertEqual(romequal.read_tables(release=True), set())
        self.assertEqual(len(romequal.read_tables()), len(windows.read_tables()))

    def test_a_list_without_rows_and_without_its_first_line_stops_every_reader(self):
        """Windows.py reads the list with read_tables, and only marks looked at the first line, so an empty or
        damaged list passed in a test package and in a release."""
        texts = "", "\n", "# wrong\n", "\n" + romequal.HEADER
        lists = [self.write(f"{i}.tsv", text) for i, text in enumerate(texts)]
        readers = {"test package": romequal.read_tables, "rows": romequal.read_rows, "marks": romequal.marks,
                   "release": lambda path: romequal.read_tables(path, release=True), "owner": romequal.owner_fields}
        for path in [*lists, self.folder / "missing.tsv"]:
            for name, read in readers.items():
                with self.subTest(name, path=path.name), \
                        self.assertRaisesRegex(romequal.Stop, "is missing or has no rows"):
                    read(path)
        # The package check of windows.py, in both settings, on a package without any run.
        self.write("a.exe", b"no run")
        for release in False, True:
            with self.subTest("windows.py", release=release), patch("sys.stdout", io.StringIO()), \
                    self.assertRaisesRegex(romequal.Stop, "is missing or has no rows"):
                known = windows.read_tables(lists[0], release)
                windows.check_game_data(self.folder, {"a.exe": "x"}, None, known, release)

    def test_a_release_accepts_only_owner_rows(self):
        path = self.write("known.tsv", self.rows("owner", "test"))
        self.assertEqual(romequal.read_tables(path), {("a.exe", "000000000000", 100),
                                                      ("a.exe", "000000000001", 101), ("b.exe", "000000000001", 101)})
        # A release takes an owner row's run only at its places.
        self.assertEqual(romequal.read_tables(path, release=True),
                         {("a.exe", "000000000000", 100, 0x10), ("a.exe", "000000000000", 100, 0x40)})
        self.assertEqual(romequal.marks(path), {("000000000000", 100, "a.exe"): "owner",
                                                ("000000000001", 101, "a.exe"): "test",
                                                ("000000000001", 101, "b.exe"): "test"})
        self.assertEqual(romequal.owner_fields(path), {("000000000000", 100, "a.exe"): ("0x10,0x40",
                                                                                         "built from source")})
        with self.assertRaisesRegex(romequal.Stop, "000000000000 of 100 bytes in a.exe both owner and test"):
            romequal.marks(self.write("two.tsv", self.rows("owner") + self.rows("test")))

    def test_a_row_without_a_mark_stops(self):
        for text in self.rows("maybe"), self.rows("test").replace("\ttest", ""), self.rows("test").replace("100", "x"):
            with self.subTest(text), self.assertRaisesRegex(romequal.Stop, "row 1 is not"):
                romequal.read_rows(self.write("known.tsv", text))

    def test_an_owner_row_has_one_file_its_places_and_the_proof(self):
        """An owner row lists the file, the places, the length and the proof that the file is built
        without ROM input. A test row has none of them."""
        owner = self.rows("owner")
        for text, why in ((owner.replace("\t0x10,0x40\tbuilt from source", ""), "only an owner row"),
                          (self.rows("test").replace("\n", "\t0x10\tproof\n").replace("# comment\t0x10\tproof", "# c"),
                           "only an owner row"),
                          (owner.replace("a.exe\towner", "a.exe,b.exe\towner"), "names one file"),
                          (owner.replace("a.exe\towner", "\towner"), "names one file"),
                          (owner.replace("a.exe\towner", " \towner"), "names one file"),
                          (owner.replace("0x10,0x40", "16"), "its places"),
                          (owner.replace("built from source", " "), "the proof")):
            with self.subTest(why), self.assertRaisesRegex(romequal.Stop, why):
                romequal.read_rows(self.write("known.tsv", text))

    def test_two_owner_rows_of_one_run_in_one_file_stop(self):
        """Two owner rows with the same SHA-1, length and file (a run at 0x600 and at 0x700, each with its own
        proof) became one key in owner_fields, so tables.py kept one row and dropped the other place and its proof. A
        release with the run only at the dropped place then passed. Every reader of the list stops on such a list:
        the places of one run in one file belong in one row."""
        row = "{}\t136\ttable\tgX\tlibrary: x.obj\tconker-gpu.dll\towner\t{}\t{}\n"
        text = "# c\n" + row.format("0123456789ab", "0x600", "proof A") + row.format("0123456789ab", "0x700", "proof B")
        path = self.write("known.tsv", text)
        for read in (romequal.read_rows, romequal.owner_fields, romequal.marks, romequal.read_tables,
                     lambda p: romequal.read_tables(p, release=True)):
            why = "row 2: a second owner row of the run 0123456789ab of 136 bytes in conker-gpu.dll"
            with self.subTest(read), self.assertRaisesRegex(romequal.Stop, why):
                read(path)
        # One row with both places is the form that keeps both.
        one = "# c\n" + row.format("0123456789ab", "0x600,0x700", "proof A")
        path = self.write("one.tsv", one)
        self.assertEqual(romequal.read_tables(path, release=True), {("conker-gpu.dll", "0123456789ab", 136, 0x600),
                                                                    ("conker-gpu.dll", "0123456789ab", 136, 0x700)})
        self.assertEqual(romequal.owner_fields(path), {("0123456789ab", 136, "conker-gpu.dll"): ("0x600,0x700",
                                                                                                  "proof A")})
        # Another file, or another run in the same file, is a row of its own.
        romequal.read_rows(self.write("other.tsv", text.replace("conker-gpu.dll\towner\t0x700",
                                                                "presenter.exe\towner\t0x700")))
        romequal.read_rows(self.write("run.tsv", text.replace("0123456789ab\t136\ttable\tgX\tlibrary: x.obj\t"
                                                              "conker-gpu.dll\towner\t0x700",
                                                              "0123456789ac\t136\ttable\tgX\tlibrary: x.obj\t"
                                                              "conker-gpu.dll\towner\t0x700")))

    def test_two_spellings_of_one_length_are_one_run(self):
        """The second owner row check compared the length as text, so 136 and 0136 were two runs
        there, while owner_fields reads both as 136 and tables.py dropped a place and its proof again. A length is a
        number written without a leading zero or a sign, and the check compares numbers."""
        row = "0123456789ab\t{}\ttable\tgX\tlibrary: x.obj\tconker-gpu.dll\towner\t{}\tproof {}\n"
        for first, second in ("136", "0136"), ("0136", "136"):
            text = "# c\n" + row.format(first, "0x700", "A") + row.format(second, "0x600", "B")
            path = self.write("known.tsv", text)
            for read in (romequal.read_rows, romequal.owner_fields, romequal.marks, romequal.read_tables,
                         lambda p: romequal.read_tables(p, release=True)):
                with self.subTest((first, second, read)), self.assertRaises(romequal.Stop):
                    read(path)
        for length in "0136", "+136", "-136", " 136", "0", "١٣٦":
            with self.subTest(length), self.assertRaisesRegex(romequal.Stop, "row 1 is not"):
                romequal.read_rows(self.write("one.tsv", "# c\n" + row.format(length, "0x600", "A")))
            with self.subTest(length), self.assertRaisesRegex(romequal.Stop, "row 1 is not"):
                romequal.read_rows(self.write("test.tsv", f"0123456789ab\t{length}\ttable\tgX\tx.c\ta.exe\ttest\n"))

    def test_an_owner_row_is_one_file_of_the_package(self):
        """The check keys a program by its base name, so two package files with the same base name
        shared one owner row. With the run at 0x40 only in program/conker-gpu.dll and the run at 0x200 only in
        program/other/conker-gpu.dll, the places of the row were all used, though no one file held both (an
        owner row names one file). The package check stops on two programs with one base name (also in another
        case, as Windows reads names)."""
        index = romequal.new_index(32, overlaps=True)
        index.add("game data", TABLE)
        run = TABLE[64:200]
        known = {("conker-gpu.dll", romequal.short(run), len(run), at) for at in (0x40, 0x200)}

        def program(*places):
            data = bytearray(b"MZ" + bytes(0x400))
            for at in places:
                data[at:at + len(run)] = run
            return bytes(data)

        def check(files):
            with patch("sys.stdout", io.StringIO()):
                windows.check_game_data(self.folder, {name: "port/build/x" for name in files}, index, known,
                                        release=True)

        self.write("program/conker-gpu.dll", program(0x40, 0x200))
        check(["program/conker-gpu.dll"])
        self.write("program/conker-gpu.dll", program(0x40))
        with self.assertRaisesRegex(windows.Stop, "lists runs that no program holds"):
            check(["program/conker-gpu.dll"])
        self.write("program/other/conker-gpu.dll", program(0x200))
        with self.assertRaisesRegex(windows.Stop, "program/conker-gpu.dll and program/other/conker-gpu.dll have "
                                                  "one base name"):
            check(["program/conker-gpu.dll", "program/other/conker-gpu.dll"])
        self.write("program/other/Conker-GPU.dll", program(0x200))
        with self.assertRaisesRegex(windows.Stop, "one base name"):
            check(["program/conker-gpu.dll", "program/other/Conker-GPU.dll"])
        # A text file may share a base name with nothing that is a program: only programs are keyed by it.
        self.write("program/conker-gpu.dll", program(0x40, 0x200))
        self.write("licenses/conker-gpu.txt", "x")
        check(["program/conker-gpu.dll", "licenses/conker-gpu.txt"])

    def test_tables_stops_on_two_owner_rows_before_it_writes(self):
        """Tables.py reads the marks and the fields first, so a list with two owner rows of one run in
        one file stops it before it searches or writes, and the list stays as it was."""
        import tables
        row = "0123456789ab\t136\ttable\tgX\tlibrary: x.obj\tconker-gpu.dll\towner\t{}\tproof\n"
        text = "# c\n" + row.format("0x600") + row.format("0x700")
        path = self.write("known-tables.tsv", text)
        with patch.object(tables.romequal, "TABLES", path), \
                patch.object(sys, "argv", ["tables.py", "--rom", "x", "--extracted", "y", "--out", str(path)]), \
                patch.object(tables.romequal, "release_index", side_effect=AssertionError("searched")), \
                self.assertRaisesRegex(romequal.Stop, "a second owner row"):
            tables.main()
        self.assertEqual(path.read_text(), text)

    def test_a_release_stops_on_a_test_row(self):
        index = romequal.gamedatacheck.Index()
        index.add("game data", TABLE)
        run = TABLE[64:200]
        row = ("a.exe", romequal.short(run), len(run))
        with patch("sys.stdout", io.StringIO()):
            self.assertEqual(romequal.check_program("p/a.exe", b"MZ\0" + run, index, {row}), {row})
            with self.assertRaisesRegex(romequal.Stop, "at this place in an owner row, and this is a release "
                                                       "build"):
                romequal.check_program("p/a.exe", b"MZ\0" + run, index, {row}, release=True)
            # An owner row of the run at its place, and the same row at another place.
            self.assertEqual(romequal.check_program("p/a.exe", b"MZ\0" + run, index, {row + (3,)}, release=True),
                             {row + (3,)})
            with self.assertRaisesRegex(romequal.Stop, "at this place"):
                romequal.check_program("p/a.exe", b"MZ\0" + run, index, {row + (4,)}, release=True)
        romequal.check_all_used({row}, {row})
        with self.assertRaisesRegex(romequal.Stop, "that no program holds"):
            romequal.check_all_used({row}, set())

    def test_the_window_sets_the_shortest_run(self):
        for window, least in (32, 63), (16, 31):
            index = romequal.gamedatacheck.Index(window, window)
            index.add("game data", TABLE)
            with self.subTest(window):
                self.assertEqual(len(romequal.copied_runs(b"\xff" + TABLE[10:10 + least] + b"\xff", index)), 1)
                self.assertEqual(romequal.copied_runs(b"\xff" + TABLE[10:9 + least] + b"\xff", index), [])

    def test_names_and_paths_are_searched_too(self):
        game = b"conker/src/game/chapter_select_menu_entries.c.main_loop_" * 2  # each window only of PATHLIKE
        for index, found in (romequal.new_index(), 1), (romequal.gamedatacheck.Index(), 0):
            index.add("game data", game)
            with self.subTest(index.every_window):
                self.assertEqual(len(romequal.copied_runs(b"\xff" + game + b"\xff", index)), found)

    def test_tables_replaces_the_list_only_at_the_end(self):
        import tables
        path = self.write("known-tables.tsv", "old\n")
        with patch.object(tables.os, "replace", side_effect=OSError("disk full")), \
                self.assertRaisesRegex(OSError, "disk full"):
            tables.write_list(path, "new\n")
        self.assertEqual((path.read_text(), sorted(p.name for p in self.folder.iterdir())),
                         ("old\n", ["known-tables.tsv"]))
        with patch("sys.stderr", io.StringIO()):
            tables.write_list(path, "new\n")
        self.assertEqual((path.read_text(), sorted(p.name for p in self.folder.iterdir())),
                         ("new\n", ["known-tables.tsv"]))
        self.assertNotIn("> port/package/known-tables.tsv", tables.__doc__)

    def test_the_search_has_one_home(self):
        for name in "Stop", "swapped", "game_index", "short", "copied_runs", "read_tables":
            self.assertIs(getattr(windows, name), getattr(romequal, name), name)
        self.assertNotIn("def swapped", (windows.HERE / "windows.py").read_text())
        self.assertNotIn("def copied_runs", (windows.HERE / "tables.py").read_text())


class ProgramIndex(unittest.TestCase):
    """The search with overlaps (romequal.ProgramIndex), which the ROM table tool uses."""

    def test_a_short_copy_does_not_hide_a_longer_one_that_overlaps_it(self):
        """A copy of 24 bytes of A, and inside it a copy of 31 bytes of B that ends before B's next window. The scan of
        gamedatacheck.Index goes on at the end of the first copy and misses the second one."""
        rng = random.Random(994)
        a, b = bytearray(rng.randbytes(64)), bytearray(rng.randbytes(64))
        b[16:32] = a[8:24]
        b[15] = a[7] ^ 1
        data = bytearray(rng.randbytes(16)) + a[0:24] + b[32:47] + bytes([b[47] ^ 1]) + rng.randbytes(16)
        data = bytes(data)
        old, new = romequal.new_index(16), romequal.new_index(16, overlaps=True)
        for index in old, new:
            index.add("A", bytes(a))
            index.add("B", bytes(b))
        self.assertEqual(data[24:55], bytes(b[16:47]))
        self.assertNotIn((24, "B", 16, 31), list(old.find(data)))
        self.assertEqual([h for h in new.find(data) if h[3] >= 31], [(24, "B", 16, 31)])
        self.assertIn((16, "A", 0, 24), new.find(data))

    def test_a_run_inside_a_run_whose_later_windows_are_not_indexed(self):
        """B starts inside A, and B's only indexed window starts there: its next window holds only zero bytes, which
        the index leaves out. A search that goes on behind A's end - 2 * window + 2 misses B. The release
        check of a package must stop on B when only A has a row."""
        d = bytes(range(64)) + bytes(32) + bytes(range(100, 131))
        index = romequal.new_index(32, overlaps=True)
        index.add("A", d[:95])
        index.add("B", d[32:])
        self.assertEqual(index.find(d), [(0, "A", 0, 95), (32, "B", 0, 95)])
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        (Path(folder.name) / "a.exe").write_bytes(d)
        known = {("a.exe", romequal.short(d[:95]), 95, 0)}
        with patch("sys.stdout", io.StringIO()), \
                self.assertRaisesRegex(windows.Stop, "a.exe: 95 bytes at 32 are bytes of B at 0x0"):
            windows.check_game_data(Path(folder.name), {"a.exe": "port/build/a.exe"}, index, known, release=True)

    def test_a_run_inside_a_run_found_through_a_third_source(self):
        """C (from S) starts inside A (from X) and ends after it. Each window of C that S indexes holds only
        zero bytes, so S indexes none. T indexes one window of C, deep inside A. The search must follow that window
        into S as well, also inside A."""
        rng = random.Random(7)
        pre, head, tail = rng.randbytes(100), rng.randbytes(15), rng.randbytes(15)
        data = pre + head + bytes(128) + tail + b"\x55" * 48
        x = data[:195] + b"\xee" + rng.randbytes(16)
        s = b"\xaa" + data[100:258] + b"\xbb" * 16
        t = data[110:126] + b"\xcc" * 16
        index = romequal.new_index(16, overlaps=True)
        for name, source in ("X", x), ("S", s), ("T", t):
            index.add(name, source)
        self.assertEqual(index.find(data), [(0, "X", 0, 195), (100, "S", 1, 158)])
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        (Path(folder.name) / "a.exe").write_bytes(data)
        known = {("a.exe", romequal.short(data[:195]), 195, 0)}
        with patch("sys.stdout", io.StringIO()), \
                self.assertRaisesRegex(windows.Stop, "a.exe: 158 bytes at 100 are bytes of S at 0x1"):
            windows.check_game_data(Path(folder.name), {"a.exe": "port/build/a.exe"}, index, known, release=True)

    def test_a_run_whose_own_windows_are_not_indexed(self):
        """Each indexed window of B has fewer than 4 different byte values, but a window between two of them is
        indexed in A. The search follows that window into B too and finds all of B."""
        b = bytes(30) + bytes([1, 2, 3, 4]) + bytes(62)
        index = romequal.new_index(32, overlaps=True)
        index.add("A", b[16:48])
        index.add("B", b)
        self.assertEqual(index.find(b), [(0, "B", 0, 96)])

    def test_a_window_with_too_many_places_stops(self):
        """The search follows ProgramIndex.TRIES places of a window in each source. More stop it: a run behind the
        places it did not follow would be missed."""
        chunk = bytes(range(16))
        index = romequal.new_index(16, overlaps=True)
        index.add("A", chunk * (romequal.ProgramIndex.TRIES + 1))
        with self.assertRaisesRegex(romequal.Stop, "more than 256 places in A"):
            index.find(b"\xff" + chunk + b"\xfe")
        index = romequal.new_index(16, overlaps=True)
        index.add("A", chunk * romequal.ProgramIndex.TRIES)
        self.assertEqual(index.find(b"\xff" + chunk + b"\xfe")[0][1:], ("A", 0, 16))

    def test_a_name_is_found(self):
        """The program search keeps the windows of names and paths, which the repository check leaves out."""
        name = b"some/path/of_a_game_file_name.bin_and_more"
        index = romequal.new_index(16, overlaps=True)
        index.add("A", b"\1" + name + b"\2")
        self.assertEqual([h[1:] for h in index.find(b"\3" + name + b"\4")], [("A", 1, len(name))])


class AllowCheck(Folder):
    """allowcheck.py over the commits of a small repository."""

    def git(self, *args, check=True):
        env = dict(os.environ, GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@t", GIT_COMMITTER_NAME="t",
                   GIT_COMMITTER_EMAIL="t@t", GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1")
        return subprocess.run(["git", "-C", self.folder, *args], check=check, capture_output=True, text=True,
                              env=env).stdout

    def commit(self, text, message, name=allowcheck.LIST):
        self.write(name, text)
        self.git("add", "-A")
        self.git("commit", "-q", "-m", message)

    def setUp(self):
        super().setUp()
        self.git("init", "-q", "-b", "port")
        self.git("remote", "add", "private", "nowhere")  # with this remote only the older trailer counts (allowcheck.py)
        self.commit("a\ttest\n", "start")
        self.git("branch", "base")
        self.git("switch", "-q", "-c", "work")

    def problems(self, rulings=None):
        return allowcheck.problems("base", rulings, self.folder)

    def test_other_changes_need_no_trailer(self):
        self.commit("x", "other file", "port/other.txt")
        self.assertEqual(self.problems(), [])

    def test_a_change_of_the_list_needs_a_trailer(self):
        self.commit("a\ttest\nb\ttest\n", "add a row")
        found = self.problems()
        self.assertEqual(len(found), 1)
        self.assertRegex(found[0], r"add a row: changes port/package/known-tables.tsv and has no trailer")
        self.commit("a\ttest\nb\ttest\nc\ttest\n", "add a row\n\nOwner-Ruling: 12")
        self.assertEqual(len(self.problems()), 1)  # the first commit still has none

    def test_the_trailer_is_in_the_last_paragraph(self):
        self.commit("a\ttest\nb\ttest\n", "add\n\nOwner-Ruling: 12\n\nCo-Authored-By: t <t@t>")
        self.assertEqual(len(self.problems()), 1)
        self.commit("a\ttest\nb\ttest\nc\ttest\n", "add\n\nOwner-Ruling: 12\nCo-Authored-By: t <t@t>")
        self.assertEqual(len(self.problems()), 1)  # only the first commit

    def test_an_approval_with_a_reason(self):
        self.git("remote", "remove", "private")  # now the form with the reason counts too
        self.commit("a\ttest\nb\ttest\n", "add\n\nAllow-List-Approval: the table grew by one byte\nCo-Authored-By: t <t@t>")
        self.assertEqual(self.problems(), [])
        # With a list of numbered decisions the check needs the older form.
        self.assertRegex(" ".join(self.problems("Ruling 12: tea\n")), "has no trailer line 'Owner-Ruling: N'")
        # A trailer that git folds into two lines is one value.
        self.commit("a\tz\n", "c\n\nAllow-List-Approval: the table\n  grew by one byte")
        self.assertEqual(self.problems(), [])
        for value in "yes", "approved 77", "1 2 3":
            self.commit(f"a\t{value}\n", f"c {value}\n\nAllow-List-Approval: {value}")
            self.assertRegex(self.problems()[0], f"'Allow-List-Approval: {value}' does not name a reason")
            self.git("reset", "-q", "--hard", "HEAD^")
        self.commit("a\tq\n", "c\n\nAllow-List-Approval: in the wrong paragraph\n\nCo-Authored-By: t <t@t>")
        self.assertRegex(" ".join(self.problems()), "has no trailer line 'Allow-List-Approval: REASON'")

    def test_trailers(self):
        self.commit("a\towner\n", "mark\n\nOwner-Ruling: 31e")
        self.assertEqual(self.problems(), [])
        rulings = "Ruling 31: (a) apples (e) eggs\n- 22: flour\n15. sugar\n"
        self.assertEqual(self.problems(rulings), [])
        self.commit("a\towner\nb\towner\n", "add\n\nOwner-Ruling: 40")
        self.assertEqual(self.problems(), [])
        self.assertRegex(" ".join(self.problems(rulings)), "number 40 is not in the list")
        for value in "22", "15":
            self.commit(f"a\t{value}\n", f"c\n\nOwner-Ruling: {value}")
            self.assertEqual(len(self.problems(rulings)), 1, value)  # only 40
        self.commit("a\tz\n", "c\n\nOwner-Ruling: soon")
        self.assertRegex(" ".join(self.problems()), "'Owner-Ruling: soon' is not a number")
        self.assertFalse(allowcheck.known_ruling("3", "Ruling 31: x\n- 311: x\n"))
        # A part of a decision must be in the line of that decision.
        self.assertTrue(allowcheck.known_ruling("31e", "Ruling 31: (a) x. (e) y.\n"))
        self.assertFalse(allowcheck.known_ruling("31z", "Ruling 31: (a) x. (e) y.\n"))
        self.assertFalse(allowcheck.known_ruling("31e", "Ruling 31: (a) x.\nRuling 32: (e) y.\n"))

    def test_parts_on_lines_of_their_own(self):
        """The parts of a decision stand in its block, also on lines of their own: "a." lines after
        "Ruling N" or "## Ruling N" (also after a blank line), "(a)" lines under "N.", and "(b)" on a following line of
        "- N:". The block ends at the next decision or heading. The list is made up."""
        rulings = ("## Ruling 20: fruit\n\na. Apples.\nb. Pears.\n\n## Vegetables\n\nc. Not 20.\n"
                   "Ruling 21:\na. Bread.\nb. Butter.\nRuling 22:\na. Salt.\n"
                   "24. Drinks:\n   (a) Tea.\n   (c) Milk.\n25. Cake.\n"
                   "- 26: dishes. (a) A big\n  bowl. (b) A plate.\n- 27: spoons.\n"
                   "28a. A fork.\nRuling 23:\na.\nThe text of 23a.\n")
        for value in "20a", "20b", "21a", "21b", "22a", "24a", "24c", "26a", "26b", "28a", "23a":
            self.assertTrue(allowcheck.known_ruling(value, rulings), value)
        for value in "20c", "21c", "22b", "24b", "26c", "28b", "25a":
            self.assertFalse(allowcheck.known_ruling(value, rulings), value)

    def test_a_number_that_names_no_one_decision(self):
        """A number that two numbered lists of the file have names no one decision."""
        rulings = "## First list\n1. A.\n2. B.\n## Second list\n1. C.\n15. D.\nRuling 20:\n"
        self.assertFalse(allowcheck.known_ruling("1", rulings))
        self.assertTrue(allowcheck.known_ruling("2", rulings))  # one line only
        self.assertTrue(allowcheck.known_ruling("15", rulings))
        self.assertTrue(allowcheck.known_ruling("20", rulings))
        self.assertFalse(allowcheck.known_ruling("3", rulings))
        self.assertFalse(allowcheck.known_ruling("2", rulings.replace("2. B.\n", "")))  # not a part of 20
        self.assertFalse(allowcheck.known_ruling("20", rulings + "Ruling 20: again\n"))
        # A mention of a decision inside a line does not start it.
        self.assertFalse(allowcheck.known_ruling("12", "Ruling 30: see Ruling 12 there.\n"))

    def test_a_missing_base_stops_with_a_reason(self):
        """port/tests/test_portbase.py has the other cases of a missing base."""
        with self.assertRaisesRegex(SystemExit, "the base nothere is not a commit .* PORT_BASE_REF=REF"):
            allowcheck.problems("nothere", None, self.folder)
        run = subprocess.run([sys.executable, str(PORT / "package/allowcheck.py")], capture_output=True, text=True,
                             env=dict(os.environ, PORT_BASE_REF="refs/heads/no-such-branch"))
        self.assertEqual(run.returncode, 1)
        self.assertIn("the base refs/heads/no-such-branch is not a commit", run.stderr)
        # port/ci.sh runs the check in the container: port/toolchain/run.sh passes the variable on.
        self.assertIn('ENVS+=(-e "PORT_BASE_REF=$PORT_BASE_REF")', (PORT / "toolchain/run.sh").read_text())

    def test_a_side_branch_that_adds_and_removes_a_row_is_checked(self):
        self.git("switch", "-q", "-c", "side")
        self.commit("a\ttest\nb\ttest\n", "add a row")
        self.commit("a\ttest\n", "remove it again")
        self.git("switch", "-q", "work")
        self.commit("x", "other file", "port/other.txt")
        self.git("merge", "-q", "--no-ff", "-m", "merge side", "side")
        found = self.problems()
        self.assertEqual(len(found), 2, found)
        titles = sorted(line.split(": ")[0].split(" ", 1)[1] for line in found)
        self.assertEqual(titles, ["add a row", "remove it again"])

    def test_a_change_that_is_not_committed_stops(self):
        self.write(allowcheck.LIST, "a\towner\n")
        self.assertRegex(" ".join(self.problems()), "has changes that are not committed")

    def test_a_merge_is_checked_only_for_its_own_change(self):
        self.commit("a\ttest\nb\ttest\n", "add\n\nOwner-Ruling: 12")
        self.git("switch", "-q", "-c", "side", "base")
        self.commit("x", "side", "port/other.txt")
        self.git("switch", "-q", "work")
        self.git("merge", "-q", "--no-ff", "-m", "merge side", "side")
        self.assertEqual(self.problems(), [])
        # A merge whose list differs from both parents.
        self.git("switch", "-q", "side")
        self.commit("a\ttest\nz\ttest\n", "side change\n\nOwner-Ruling: 12")
        self.git("switch", "-q", "work")
        self.git("merge", "-q", "--no-ff", "-m", "evil merge", "side", check=False)
        self.write(allowcheck.LIST, "a\towner\n")
        self.git("add", "-A")
        self.git("commit", "-q", "--no-edit")
        found = self.problems()
        self.assertEqual(len(found), 1)
        self.assertRegex(found[0], "evil merge: changes")


if __name__ == "__main__":
    unittest.main()
