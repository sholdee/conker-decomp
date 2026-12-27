"""The Linux AppImage (port/package/appimage.py, appimage-files.tsv, linux/).

These tests need no network, no podman and no built program. The smoke runs of a real AppImage are
port/package/appimage_test.py.
"""
import contextlib
import fcntl
import hashlib
import os
import shutil
from pathlib import Path
import re
import socket
import struct
import subprocess
import sys
import tarfile
import tempfile
import time
import unittest
from unittest import mock

PORT = Path(__file__).resolve().parents[1]
REPO = PORT.parent
sys.path[:0] = [str(PORT / "package"), str(PORT / "tools")]
import appimage  # noqa: E402
import appimage_test  # noqa: E402
import romequal  # noqa: E402

TEST = {"version": "1.0.0", "holder": "the Sloprano 64 authors", "release": False}
LICENSES = "usr/share/licenses/sloprano64/"


def make_elf(symbols=(), sections=()):
    """A little-endian 64-bit ELF file with a .symtab of (name, address, size) and extra (name, address, data)
    sections."""
    strings, names = bytearray(b"\0"), bytearray(b"\0")

    def add(table, text):
        table.extend(text.encode() + b"\0")
        return len(table) - len(text) - 1
    symtab = bytes(24) + b"".join(struct.pack("<IBBHQQ", add(strings, n), 0x11, 0, 1, a, s) for n, a, s in symbols)
    # (name, type, address, data, link, entry size): null, the section names, the strings, the symbols, the extras.
    body = [("", 0, 0, b"", 0, 0), (".shstrtab", 3, 0, None, 0, 0), (".strtab", 3, 0, bytes(strings), 0, 0),
            (".symtab", 2, 0, symtab, 2, 24)] + [(n, 1, a, d, 0, 0) for n, a, d in sections]
    offsets = [add(names, n) if n else 0 for n, *_ in body]
    body[1] = (".shstrtab", 3, 0, bytes(names), 0, 0)
    data, headers = bytearray(64), []
    for (name, kind, address, blob, link, entsize), at in zip(body, offsets):
        headers.append(struct.pack("<IIQQQQIIQQ", at, kind, 0, address, len(data) if blob else 0, len(blob), link,
                                   0, 1, entsize))
        data += blob
    shoff = len(data)
    data += b"".join(headers)
    data[:16] = b"\x7fELF\x02\x01\x01" + bytes(9)
    struct.pack_into("<Q", data, 0x28, shoff)
    struct.pack_into("<HHH", data, 0x3A, 64, len(headers), 1)
    return bytes(data)


class Folder(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def write(self, name, data, mode=0o644):
        path = self.folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data if isinstance(data, bytes) else data.encode())
        path.chmod(mode)
        return path


class FileList(unittest.TestCase):
    files = appimage.read_list()

    def test_the_list_has_the_parts_of_an_appimage(self):
        for name in ("AppRun", "sloprano64.desktop", "sloprano64.png", ".DirIcon", "usr/lib/libconker-gpu.so",
                     "usr/lib/sloprano64/sloprano64",
                     "usr/lib/sloprano64/conker", "usr/lib/sloprano64/conker-play", "usr/lib/sloprano64/presenter",
                     "usr/lib/sloprano64/version.txt", appimage.NOTICE, LICENSES + "Sloprano64.txt"):
            self.assertIn(name, self.files)
        self.assertEqual(self.files[".DirIcon"], "link:sloprano64.png")
        self.assertEqual(self.files["usr/lib/sloprano64/version.txt"], "version:")

    def test_no_python_in_the_player_package(self):
        # The native launcher replaces start.py, play and the other Python modules.
        appimage.windows.check_no_python(self.files)
        for name, source in self.files.items():
            self.assertNotRegex(name + source, r"\.py\b|python|/play$", name)

    def test_the_launcher_is_beside_the_programs_that_it_looks_for(self):
        # play::programs() takes the programs beside the launcher, and version.txt there marks a package.
        folder = "usr/lib/sloprano64/"
        self.assertEqual({n for n in self.files if n.startswith(folder)},
                         {folder + n for n in ("sloprano64", "conker", "conker-play", "presenter", "version.txt")})

    def test_conker_play_finds_the_library_through_its_runpath(self):
        # The release build links conker-play with RUNPATH $ORIGIN/.. (port/package/release/build.sh).
        play = Path(next(n for n in self.files if n.endswith("/conker-play")))
        self.assertEqual((play.parent.parent / "libconker-gpu.so").as_posix(), "usr/lib/libconker-gpu.so")
        self.assertIn("usr/lib/libconker-gpu.so", self.files)

    def test_each_repository_source_exists(self):
        for name, source in self.files.items():
            if ":" in source or source.startswith("port/build/"):
                continue
            self.assertTrue((REPO / source).is_file(), f"{name}: {source}")

    def test_the_licenses_are_in_their_folder_and_notice_names_each_one(self):
        notice = (REPO / self.files[appimage.NOTICE]).read_text(encoding="utf-8")
        named = set(re.findall(r"\b([\w.+-]+\.(?:txt|md))\b", notice)) - {"NOTICE.txt"}
        present = {n[len(LICENSES):] for n in self.files if n.startswith(LICENSES)} - {"NOTICE.txt"}
        self.assertEqual(named, present)
        for name in self.files:
            if "license" in name.lower() and not name.startswith(LICENSES):
                self.fail(f"{name} is outside {LICENSES}")

    def test_no_windows_runtime_license(self):
        for name in self.files:
            self.assertNotRegex(name, r"mingw|llvm\.txt")

    def test_the_part_licenses_are_known_to_the_check(self):
        for name in appimage.PART_LICENSES:
            self.assertTrue(name.startswith(LICENSES), name)

    def test_the_readme_is_the_one_for_linux(self):
        self.assertEqual(self.files["usr/share/doc/sloprano64/README.txt"], "port/package/README-linux.txt")

    def test_a_row_without_a_tab_or_twice_stops(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, "list.tsv")
            for text, stop in (("a\tb\na\tc\n", "twice"), ("a b\n", "TAB")):
                path.write_text(text)
                with self.subTest(text), self.assertRaisesRegex(romequal.Stop, stop):
                    appimage.read_list(path)


def options(containerfile):
    """The version, the SHA-256 and the CMake options of the SDL build of a Containerfile."""
    text = containerfile.read_text()
    return re.search(r"ARG SDL2_VERSION=(\S+)", text)[1], re.search(r"ARG SDL2_SHA256=(\S+)", text)[1], \
        set(re.findall(r"-D(SDL\w*=\w+)", text))


class Builds(unittest.TestCase):
    """The recipes of the launcher and of the runtime."""

    LAUNCHER = PORT / "package/linux/Containerfile.launcher"

    def test_the_launchers_sdl_is_that_of_its_development_build(self):
        ours, theirs = options(self.LAUNCHER), options(PORT / "launcher/sdl/Containerfile")
        self.assertEqual(ours[:2], theirs[:2])
        self.assertEqual(ours[2] - theirs[2] - {"SDL_JACK=OFF", "SDL_SNDIO=OFF"}, set())
        self.assertIn("SDL_HIDAPI=OFF", ours[2])

    def test_the_launchers_sdl_has_the_patch_of_the_release_image(self):
        # The patch removes the key table that equals bytes of the ROM. NOTICE.txt says so for all Linux programs.
        for recipe in self.LAUNCHER, PORT / "package/release/Containerfile":
            self.assertRegex(recipe.read_text(), r"(?s)\nCOPY sdl2-no-xvnc\.patch .*git apply /tmp/sdl2-no-xvnc\.patch"
                                                 r".*cmake -S /tmp/sdl2 ")

    def test_the_tag_of_the_release_image_is_that_of_its_build(self):
        key = 'cat "$here/Containerfile" "$here/sdl2-no-xvnc.patch" | sha256sum | cut -c1-16'
        self.assertIn(key, (PORT / "package/release/build.sh").read_text())
        self.assertIn('("$release/Containerfile" "$release/sdl2-no-xvnc.patch")',
                      (PORT / "package/linux/launcher.sh").read_text())
        self.assertIn('("Containerfile", "sdl2-no-xvnc.patch")', (PORT / "package/appimage.py").read_text())

    def test_the_runtime_is_built_from_pinned_sources_without_zstandard(self):
        source = PORT / "package/linux/runtime-source"
        image, build, sums = ((source / name).read_text() for name in ("Containerfile", "build.sh", "SHA256SUMS"))
        self.assertRegex(image, r"(?m)^FROM \S+@sha256:[0-9a-f]{64}$")
        self.assertIn("! grep -i zstd-static /packages.txt", image)
        self.assertIn("./configure --without-zstd", build)
        self.assertNotRegex(re.sub(r"(?m)^\s*#.*$", "", build), r"-lzstd|wget|curl")
        self.assertIn("-comp gzip", (PORT / "package/appimage.py").read_text())
        archives = re.findall(r"(?m)^[0-9a-f]{64}  (\S+)$", sums)
        self.assertEqual(len(archives), 3)
        script, readme = (PORT / "package/linux/runtime.sh").read_text(), (source / "README.txt").read_text()
        self.assertIn('patch -p1 < "$here/extracted-folder.patch"', build)
        self.assertIn("- extracted-folder.patch: ", readme)
        for name in archives:  # each source is fetched, checked and named in the text for the player
            self.assertIn(f"fetch {name} ", script)
            self.assertIn(f"- {name}: ", readme)
            self.assertIn(name[:name.index(".tar")], build)

    def test_the_runtime_is_built_from_the_archive_that_the_player_gets(self):
        script = (PORT / "package/linux/runtime.sh").read_text()
        self.assertRegex(script, r'(?s)podman run [^|]*--network none [^|]*-v "\$out/sources:/source:ro"')
        self.assertIn('source_archive(RELEASE / "runtime/sources"', (PORT / "package/appimage.py").read_text())


class Icon(unittest.TestCase):
    """The icon of the program (port/package/icon/README.md)."""

    files = appimage.read_list()
    SIZES = (16, 24, 32, 48, 64, 96, 128, 256, 512)

    def test_the_list_names_the_projects_icon_in_each_size_of_the_hicolor_theme(self):
        self.assertEqual(self.files["sloprano64.png"], "port/package/icon/png/sloprano64-256.png")
        self.assertEqual({n: s for n, s in self.files.items() if "/icons/" in n},
                         {f"usr/share/icons/hicolor/{size}x{size}/apps/sloprano64.png":
                          f"port/package/icon/png/sloprano64-{size}.png" for size in self.SIZES})

    def test_each_source_has_the_size_of_its_folder(self):
        for size in self.SIZES:
            data = (REPO / f"port/package/icon/png/sloprano64-{size}.png").read_bytes()
            self.assertEqual(appimage.png_size(data), (size, size))
        self.assertIsNone(appimage.png_size(b"no picture"))

    def test_the_icon_in_the_appdir_is_the_projects_file(self):
        with tempfile.TemporaryDirectory() as folder:
            rows = {n: s for n, s in self.files.items() if n.endswith(".png") or n == ".DirIcon"}
            appimage.make(Path(folder), rows, "abc", TEST)
            icon = (REPO / "port/package/icon/png/sloprano64-256.png").read_bytes()
            self.assertEqual(Path(folder, "sloprano64.png").read_bytes(), icon)
            self.assertEqual(Path(folder, ".DirIcon").read_bytes(), icon)


class Version(unittest.TestCase):
    def test_the_version_text_and_the_file_name(self):
        self.assertEqual(appimage.version_text(TEST, "abc123def"),
                         "Sloprano 64 1.0.0 for Linux, test package, commit abc123def\n")
        self.assertEqual(appimage.version_text(dict(TEST, release=True), "abc123def"),
                         "Sloprano 64 1.0.0 for Linux\n")
        self.assertEqual(appimage.base_name(TEST, "abc123def"), "Sloprano64-1.0.0-test.abc123def")
        self.assertEqual(appimage.base_name(dict(TEST, release=True), "abc"), "Sloprano64-1.0.0")


class AppRun(Folder):
    """linux/AppRun with a stand-in launcher that prints the number of its options, each option and
    SLOPRANO64_FOLDER."""

    def setUp(self):
        super().setUp()
        self.here = self.folder / "my App dir é"
        self.write("my App dir é/AppRun", (REPO / "port/package/linux/AppRun").read_bytes(), 0o755)
        self.write("my App dir é/usr/lib/sloprano64/sloprano64",
                   '#!/bin/sh\nprintf "launcher $#"\nprintf " [%s]" "$@" "$SLOPRANO64_FOLDER"\nexit 7\n', 0o755)

    def run_apprun(self, *words, start=None, **variables):
        env = {k: v for k, v in os.environ.items() if k not in ("APPIMAGE", "APPDIR", "SLOPRANO64_FOLDER")}
        run = subprocess.run([str(start or self.here / "AppRun"), *words], env={**env, **variables},
                             capture_output=True, text=True, timeout=30)
        self.assertEqual((run.returncode, run.stderr), (7, ""))  # the launcher's status is the status of AppRun
        return run.stdout.strip()

    def test_the_launcher_gets_all_options_and_the_folder_of_the_appimage(self):
        self.assertEqual(self.run_apprun("--renderer", "software", "my rom.z64", APPDIR=str(self.here),
                                         APPIMAGE="/home/a b/Spiele é/S.AppImage"),
                         "launcher 3 [--renderer] [software] [my rom.z64] [/home/a b/Spiele é]")

    def test_an_unpacked_appimage_uses_its_own_folder(self):
        self.assertEqual(self.run_apprun(), f"launcher 0 [{self.here}]")

    def test_the_variables_of_another_appimage_do_not_count(self):
        # A file manager that is an AppImage gives its APPIMAGE and APPDIR to the programs that it starts.
        self.assertEqual(self.run_apprun(APPDIR="/tmp/.mount_other", APPIMAGE="/opt/Files.AppImage"),
                         f"launcher 0 [{self.here}]")
        self.assertEqual(self.run_apprun(APPIMAGE="/opt/Files.AppImage", SLOPRANO64_FOLDER="/opt"),
                         f"launcher 0 [{self.here}]")

    def test_apprun_follows_links(self):
        os.symlink(self.here / "AppRun", self.folder / "start")
        os.symlink(self.here, self.folder / "mount")
        self.assertEqual(self.run_apprun(start=self.folder / "start"), f"launcher 0 [{self.here}]")
        self.assertEqual(self.run_apprun(APPDIR=str(self.folder / "mount"), APPIMAGE="/g/S.AppImage"),
                         "launcher 0 [/g]")

    def test_without_a_session_bus_no_library_starts_one(self):
        self.write("my App dir é/usr/lib/sloprano64/sloprano64",
                   '#!/bin/sh\necho "bus [${DBUS_SESSION_BUS_ADDRESS-none}]"\nexit 7\n', 0o755)
        run = self.folder / "run"
        run.mkdir()
        for given, wanted in (("", "disabled:"), ("unix:path=/run/a bus", "unix:path=/run/a bus")):
            for folder in str(run), "", "/nowhere":
                with self.subTest(given, folder=folder):
                    self.assertEqual(self.run_apprun(DBUS_SESSION_BUS_ADDRESS=given, XDG_RUNTIME_DIR=folder),
                                     f"bus [{wanted}]")
        with socket.socket(socket.AF_UNIX) as bus:  # the libraries find the bus of systemd at this place
            bus.bind(str(run / "bus"))
            self.assertEqual(self.run_apprun(DBUS_SESSION_BUS_ADDRESS="", XDG_RUNTIME_DIR=str(run)), "bus []")

    def test_apprun_needs_only_a_posix_shell(self):
        text = (self.here / "AppRun").read_text()
        self.assertTrue(text.startswith("#!/bin/sh\n"))
        self.assertNotRegex(text, r"\[\[|python|zenity")


class AppDir(Folder):
    """make() and the checks of names, modes, the desktop file, the licenses and the parts of SDL."""

    FILES = {"AppRun": "port/package/linux/AppRun", "sloprano64.desktop": "port/package/linux/sloprano64.desktop",
             "sloprano64.png": "port/package/icon/png/sloprano64-256.png", ".DirIcon": "link:sloprano64.png",
             "usr/lib/sloprano64/version.txt": "version:", appimage.NOTICE: "port/package/linux/NOTICE.txt",
             LICENSES + "Sloprano64.txt": "license:"}

    def make(self, files=None, name="AppDir"):
        folder = self.folder / name
        appimage.make(folder, files or self.FILES, "abc123def", TEST)
        return folder

    def test_make_writes_modes_links_and_generated_files(self):
        folder = self.make()
        appimage.check_names(folder, self.FILES)
        appimage.check_desktop(folder, self.FILES)
        self.assertEqual(os.readlink(folder / ".DirIcon"), "sloprano64.png")
        self.assertEqual((folder / "AppRun").stat().st_mode & 0o777, 0o755)
        self.assertEqual((folder / "sloprano64.desktop").stat().st_mode & 0o777, 0o644)
        self.assertIn("test package", (folder / "usr/lib/sloprano64/version.txt").read_text())
        self.assertIn("Copyright (c)", (folder / (LICENSES + "Sloprano64.txt")).read_text())
        self.assertIn(appimage.windows.TEST_LINE, (folder / appimage.NOTICE).read_text())
        (folder / "usr/lib/sloprano64/version.txt").write_text(appimage.version_text({**TEST, "release": True}, "abc"))
        with self.assertRaisesRegex(romequal.Stop, "the launcher does not read it as a test package"):
            appimage.check_licenses(folder, self.FILES, TEST)

    def test_the_modes_of_the_folders_do_not_come_from_the_caller(self):
        old = os.umask(0o077)
        try:
            folder = self.make()
        finally:
            os.umask(old)
        folders = [folder, *(p for p in folder.rglob("*") if p.is_dir())]
        self.assertEqual({p.stat().st_mode & 0o7777 for p in folders}, {0o755})
        appimage.check_names(folder, self.FILES)
        for path in folder, folder / "usr/lib":
            path.chmod(0o700)
            with self.subTest(path), self.assertRaisesRegex(romequal.Stop, "mode"):
                appimage.check_names(folder, self.FILES)
            path.chmod(0o755)

    def test_an_extra_file_a_missing_file_a_wrong_mode_and_a_wrong_link_stop(self):
        folder = self.make()
        (folder / "extra").write_text("x")
        with self.assertRaisesRegex(romequal.Stop, "not in the list: extra"):
            appimage.check_names(folder, self.FILES)
        (folder / "extra").unlink()
        (folder / "AppRun").chmod(0o644)
        with self.assertRaisesRegex(romequal.Stop, "AppRun: mode 644"):
            appimage.check_names(folder, self.FILES)
        (folder / "AppRun").chmod(0o755)
        (folder / ".DirIcon").unlink()
        (folder / ".DirIcon").symlink_to("/etc/hostname")
        with self.assertRaisesRegex(romequal.Stop, "links to"):
            appimage.check_names(folder, self.FILES)
        (folder / ".DirIcon").unlink()
        with self.assertRaisesRegex(romequal.Stop, "missing: .DirIcon"):
            appimage.check_names(folder, self.FILES)

    def test_the_desktop_file_needs_its_keys_and_icon(self):
        folder = self.make()
        (folder / "sloprano64.desktop").write_text("[Desktop Entry]\nType=Application\nName=x\nExec=x\nIcon=x\n")
        with self.assertRaisesRegex(romequal.Stop, "Categories"):
            appimage.check_desktop(folder, self.FILES)
        (folder / "sloprano64.desktop").write_text("[Desktop Entry]\nType=Application\nName=x\nExec=x\nIcon=other\n"
                                                   "Categories=Game;\n")
        with self.assertRaisesRegex(romequal.Stop, "other.png"):
            appimage.check_desktop(folder, self.FILES)

    def test_a_hicolor_icon_of_another_size_stops(self):
        name = "usr/share/icons/hicolor/64x64/apps/sloprano64.png"
        files = dict(self.FILES, **{name: "port/package/icon/png/sloprano64-64.png"})
        appimage.check_desktop(self.make(files), files)
        files[name] = "port/package/icon/png/sloprano64-128.png"
        with self.assertRaisesRegex(romequal.Stop, "64 x|N x N pixels"):
            appimage.check_desktop(self.make(files, "other"), files)

    def test_a_script_or_a_file_of_python_stops(self):
        folder = self.make()
        appimage.check_no_python(folder, self.FILES)
        for name, text in (("usr/bin/tool", "#!/bin/sh\n"), ("AppRun", "#!/usr/bin/env python3\n")):
            with self.subTest(name), self.assertRaisesRegex(romequal.Stop, "is a script"):
                old = (folder / name).read_bytes() if (folder / name).exists() else None
                self.write(f"AppDir/{name}", text)
                try:
                    appimage.check_no_python(folder, dict(self.FILES, **{name: "x"}))
                finally:
                    if old is not None:
                        self.write(f"AppDir/{name}", old)
        with self.assertRaises(romequal.Stop):
            appimage.check_no_python(folder, dict(self.FILES, **{"usr/lib/x.py": "port/tools/play"}))

    def test_the_notice_must_name_each_license_and_keep_the_test_line(self):
        files = dict(self.FILES, **{LICENSES + "extra.txt": "port/package/linux/licenses/zlib.txt"})
        folder = self.make(files)
        with self.assertRaisesRegex(romequal.Stop, "extra.txt"):
            appimage.check_licenses(folder, files, TEST)
        with self.assertRaisesRegex(romequal.Stop, "release must not hold"):
            appimage.check_licenses(self.make(name="other"), self.FILES, dict(TEST, release=True))

    def test_a_file_that_differs_from_its_source_stops(self):
        # For example an empty license text.
        fuse = LICENSES + "libfuse.txt"
        files = dict(self.FILES, **{fuse: "port/package/linux/licenses/libfuse.txt"})
        folder = self.make(files)
        others = {name: mock.DEFAULT for name in (
            "check_desktop", "check_licenses", "check_symbols", "check_game_programs", "check_game_data",
            "check_runtime_licenses")}

        def check():
            with mock.patch.multiple(appimage, **others, check_parts=lambda *a: {}, machine_patterns=lambda *a: []), \
                    mock.patch.object(romequal, "release_index"), mock.patch("builtins.print"):
                appimage.check(folder, files, mock.Mock(test_rows=None), TEST, b"runtime", "abc123def")
        check()
        for name in fuse, appimage.NOTICE, "sloprano64.desktop", "usr/lib/sloprano64/version.txt":
            old = (folder / name).read_bytes()
            self.write(f"AppDir/{name}", "")
            with self.subTest(name), self.assertRaisesRegex(romequal.Stop, f"{name} differs from its source"):
                check()
            self.write(f"AppDir/{name}", old)

    def test_the_licenses_of_the_runtime_are_those_of_its_source_archives(self):
        for part, text in (("fuse-3.15.0", "LGPL2.txt"), ("squashfuse-0.5.2", "LICENSE"),
                           ("type2-runtime-20251108", "LICENSE")):
            self.write(f"in/{part}/{text}", f"the license of {part}")
            (self.folder / "sources").mkdir(exist_ok=True)
            with tarfile.open(self.folder / f"sources/{part}.tar.gz", "w:gz") as tar:
                tar.add(self.folder / f"in/{part}", part)
        texts = {"libfuse.txt": "fuse-3.15.0", "squashfuse.txt": "squashfuse-0.5.2",
                 "appimage-runtime.txt": "type2-runtime-20251108"}
        for name, part in texts.items():
            self.write(f"AppDir/{LICENSES}{name}", f"the license of {part}")
        appimage.check_runtime_licenses(self.folder / "AppDir", self.folder / "sources")
        for name in texts:
            old = self.write(f"AppDir/{LICENSES}{name}", "")
            with self.subTest(name), self.assertRaisesRegex(romequal.Stop, name):
                appimage.check_runtime_licenses(self.folder / "AppDir", self.folder / "sources")
            old.write_text(f"the license of {texts[name]}")

    def test_the_committed_notice_and_list_agree(self):
        files = appimage.read_list()
        named = {n: s for n, s in files.items() if n.startswith(LICENSES) or n == appimage.NOTICE}
        appimage.make(self.folder / "lic", named, "abc", TEST)
        appimage.check_licenses(self.folder / "lic", named, TEST)

    def test_a_part_needs_its_license_file_and_only_then(self):
        sun, edid, zstd = (LICENSES + n for n in ("SDL2-libm-Sun.txt", "SDL2-edid-parse.txt", "zstd.txt"))
        program = "usr/lib/libx.so"
        self.write(program, make_elf([("SDL_uclibc_atan2", 0x1000, 8), ("decode_edid", 0x1100, 8)]), 0o755)
        files = {program: "x", sun: "y", edid: "z"}
        for name in (sun, edid, zstd):
            self.write(name, "license")
        self.assertEqual(appimage.check_parts(self.folder, files), {sun: [program], edid: [program]})
        with self.assertRaisesRegex(romequal.Stop, "must name .*SDL2-libm-Sun.txt"):
            appimage.check_parts(self.folder, {program: "x", edid: "z"})
        self.write(program, make_elf([("ZSTD_decompress", 0x1000, 8)]), 0o755)
        with self.assertRaisesRegex(romequal.Stop, "must name .*zstd.txt"):
            appimage.check_parts(self.folder, {program: "x"})
        self.write(program, make_elf([("other", 0x1000, 8)]), 0o755)
        with self.assertRaisesRegex(romequal.Stop, "must not name .*SDL2-edid-parse.txt"):
            appimage.check_parts(self.folder, {program: "x", edid: "z"})

    def test_a_program_without_a_symbol_table_stops(self):
        elf = make_elf([("other", 0x1000, 8)]).replace(b".symtab", b".sumtab")
        self.write("usr/lib/libx.so", elf, 0o755)
        with self.assertRaisesRegex(romequal.Stop, "no symbol table"):
            appimage.check_parts(self.folder, {"usr/lib/libx.so": "x"})


class Join(unittest.TestCase):
    """An AppImage is the runtime and then the squashfs image, and the runtime finds the image at its own end."""

    SQUASHFS = b"hsqs" + bytes(16) + b"\x01\x00" + b"files"

    def runtime(self):
        data = bytearray(make_elf([], [(".text", 0x1000, b"code")]))
        data[8:11] = b"AI\x02"
        return bytes(data)

    def test_the_parts_are_joined_without_a_change(self):
        self.assertEqual(appimage.join(self.runtime(), self.SQUASHFS), self.runtime() + self.SQUASHFS)

    def test_a_wrong_runtime_or_another_compression_stops(self):
        runtime = self.runtime()
        for wrong in runtime + b"x", runtime[:8] + bytes(3) + runtime[11:], b"MZ" + runtime[2:]:
            with self.assertRaisesRegex(romequal.Stop, "the runtime is not"):
                appimage.join(wrong, self.SQUASHFS)
        for wrong in self.SQUASHFS[:20] + b"\x06\x00", b"none" + self.SQUASHFS[4:]:
            with self.assertRaisesRegex(romequal.Stop, "gzip"):
                appimage.join(runtime, wrong)


class Pack(Folder):
    """main() with stand-ins for the checks and the packing: what it deletes, and what a stopped run leaves."""

    FILES = {n: s for n, s in AppDir.FILES.items() if n != "usr/lib/sloprano64/version.txt"} | {
        "usr/lib/sloprano64/version.txt": "version:"}

    def setUp(self):
        super().setUp()
        self.out = self.folder / "out"
        self.appdir = self.out / "Sloprano64.AppDir"
        self.write(f"release/runtime/{appimage.RUNTIME}", "a new runtime")
        self.rom = self.write("rom.z64", "the ROM of the player")

    def run_main(self, *words, check=None, version=lambda full=False: "abc", settings=TEST):
        def pack(folder, out, runtime):
            self.assertEqual({p.relative_to(folder).as_posix() for p in folder.rglob("*") if not p.is_dir()},
                             set(self.FILES))
            out.write_bytes(runtime)
        stand_ins = dict(read_list=lambda: self.FILES, check_builds=mock.DEFAULT, check=check or mock.DEFAULT,
                         pack=pack, source_archive=lambda sources, out, when: out.write_text("source"),
                         check_source=mock.DEFAULT, RELEASE=self.folder / "release")
        command = ["appimage.py", "--extracted", str(self.folder / "assets"), "--out", str(self.out), "--rom",
                   str(self.rom), *map(str, words)]
        with mock.patch.multiple(appimage, **stand_ins), mock.patch.object(sys, "argv", command), \
                mock.patch.object(appimage.romrelease, "need_sources"), mock.patch("builtins.print"), \
                mock.patch.object(romequal, "release_settings", lambda: settings), \
                mock.patch.object(appimage.windows, "version", version):
            appimage.main()

    def names(self):
        return sorted(p.name for p in self.out.iterdir())

    MADE = ["Sloprano64-1.0.0-test.abc-runtime-source.tar", "Sloprano64-1.0.0-test.abc-x86_64.AppImage",
            "Sloprano64.AppDir"]

    def test_a_second_run_takes_the_place_of_the_first(self):
        self.run_main()
        self.assertEqual(self.names(), self.MADE)
        self.write("out/Sloprano64.AppDir/AppRun", "old")
        self.run_main()
        self.assertEqual(self.names(), self.MADE)
        self.assertEqual((self.appdir / "AppRun").read_bytes(), (REPO / self.FILES["AppRun"]).read_bytes())

    def test_the_names_of_a_release_have_no_commit(self):
        self.run_main(settings=dict(TEST, release=True))
        self.assertEqual(self.names(), [name.replace("-test.abc", "") for name in self.MADE])
        self.assertEqual((self.appdir / "usr/lib/sloprano64/version.txt").read_text(), "Sloprano 64 1.0.0 for Linux\n")
        with self.assertRaisesRegex(romequal.Stop, "A release comes from a commit"):
            self.run_main(settings=dict(TEST, release=True), version=lambda full=False: "abc-changed")

    def release(self, *words, commit="abc", settings=dict(TEST, release=True), **more):
        self.run_main(*words, settings=settings, version=lambda full=False: commit, **more)

    def test_the_record_of_a_release(self):
        """A release names no commit, so --check compares it with the record of the run that made it."""
        self.release()
        record = (self.folder / "release" / appimage.RECORD).read_text().splitlines()
        self.assertEqual(record[0], "commit abc")
        self.assertEqual({line.split(" ")[2] for line in record if line.startswith("file ")}, set(self.FILES))
        self.assertIn("file link:sloprano64.png .DirIcon", record)
        self.assertEqual([line.split(" ")[2] for line in record if line.startswith("finished ")],
                         ["Sloprano64-1.0.0-x86_64.AppImage", "Sloprano64-1.0.0-runtime-source.tar"])
        self.release("--check", self.appdir)
        # A checkout with a changed AppRun, and an AppDir with the same change.
        saved = self.folder / "saved/Sloprano64.AppDir"
        shutil.copytree(self.out, saved.parent, symlinks=True)
        self.release("--check", saved)
        (saved / "AppRun").write_text("#!/bin/sh\necho changed\n")
        with self.assertRaisesRegex(romequal.Stop, "the tree has changes"):
            self.release("--check", saved, commit="abc-changed")
        with self.assertRaisesRegex(romequal.Stop, "These files differ: AppRun"):
            self.release("--check", saved)
        with self.assertRaisesRegex(romequal.Stop, "is of commit abc, and the checkout is of commit def"):
            self.release("--check", self.appdir, commit="def")
        image, source = (self.out / f"Sloprano64-1.0.0-{end}" for end in ("x86_64.AppImage", "runtime-source.tar"))
        good = image.read_bytes(), source.read_bytes()
        for wrong, name in (((b"another", good[1]), image.name), (good[::-1], image.name), ((good[0], good[0]), source.name)):
            image.write_bytes(wrong[0])
            source.write_bytes(wrong[1])
            with self.subTest(name), self.assertRaisesRegex(romequal.Stop, f"{name} is not the file that the last run made"):
                self.release("--check", self.appdir)
            with contextlib.chdir(self.appdir), self.assertRaisesRegex(romequal.Stop, f"{name} is not the file"):
                self.release("--check", ".")
        image.write_bytes(good[0])
        source.write_bytes(good[1])
        with contextlib.chdir(self.appdir):
            self.release("--check", ".")
        # A test package after it, also of a changed tree, takes the place of the record.
        self.release(commit="abc-changed", settings=TEST)
        with self.assertRaisesRegex(romequal.Stop, "is of commit abc-changed, and the checkout is of commit abc "):
            self.release("--check", saved)
        self.release("--check", self.appdir, commit="abc-changed", settings=TEST)

    def test_a_stopped_release_leaves_no_record(self):
        self.release()

        def check(*args):
            raise romequal.Stop("a check stopped")
        with self.assertRaisesRegex(romequal.Stop, "a check stopped"):
            self.release(check=check)
        with self.assertRaisesRegex(romequal.Stop, "package-files.txt is missing"):
            self.release("--check", self.appdir)
        states = iter(["abc", "abc", "abc-changed"])
        with self.assertRaisesRegex(romequal.Stop, "the tree changed during the run"):
            self.run_main(settings=dict(TEST, release=True), version=lambda full=False: next(states))
        self.assertEqual([p.name for p in self.out.iterdir() if p.suffix != ".AppDir"], [])

    def test_an_output_folder_that_changes_the_tree_changes_no_version(self):
        # The version is the one before the packing, also if git sees a new file in --out.
        others = {name: mock.DEFAULT for name in (
            "check_names", "check_staged", "check_desktop", "check_licenses", "check_symbols", "check_game_programs",
            "check_game_data", "check_runtime_licenses", "check_no_python")}
        with mock.patch.multiple(appimage, **others, check_parts=lambda *a: {}, machine_patterns=lambda *a: []), \
                mock.patch.object(romequal, "release_index"):
            self.run_main(check=appimage.check, version=lambda full=False: "abc-changed" if self.out.exists() else "abc")
        self.assertEqual(self.names(), self.MADE)
        self.assertIn("commit abc\n", (self.appdir / "usr/lib/sloprano64/version.txt").read_text())

    def test_an_output_folder_that_git_sees_stops(self):
        # Its files would count as changed build inputs in the next run. The last three variables are against the file
        # git/ignore of the user.
        self.enterContext(mock.patch.dict(
            os.environ, GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_COUNT="1",
            GIT_CONFIG_KEY_0="core.excludesFile", GIT_CONFIG_VALUE_0=os.devnull))
        subprocess.run(["git", "init", "-q", self.folder], check=True)
        check = "--check", self.folder / "AppDir"
        for out, words, rules in (
                ("dist", (), ""), (".", (), ""), ("dist", check, ""), ("dist", (), "dist/*\n!dist/*.AppImage\n"),
                ("dist", (), "dist/*\n!dist/*.tar\n"), ("dist", (), "dist/*.*\n!dist/*.AppDir\n"),
                ("dist", (), "dist/*\n!dist/appimage-part-*\n"), ("dist", (), "dist/*\n!dist/romtables\n"),
                ("dist", check, "dist/*\n!dist/romtables\n"),
                # Only the logs in the work folder, which a killed run leaves.
                ("dist", (), "dist/**\n!dist/**/\n!dist/**/*.log\ndist/romtables/*.log\n")):
            self.write(".gitignore", "build/\n" + rules)
            self.out = self.folder / out
            with self.subTest(out, words=words, rules=rules), mock.patch.object(appimage, "REPO", self.folder), \
                    self.assertRaisesRegex(romequal.Stop, "git does not ignore"):
                self.run_main(*words)
            self.assertFalse((self.folder / "dist").exists())
        for out, rules in ("build/new", ""), ("dist", "dist/\n!dist/*.log\n"), ("dist/new/er", "dist/*\n!*.log\n"):
            self.write(".gitignore", "build/\n" + rules)
            self.out = self.folder / out
            with self.subTest(out, rules=rules), mock.patch.object(appimage, "REPO", self.folder):
                appimage.check_place(self.out)
                self.assertFalse(self.out.exists())
                self.write(f"{out}/appimage-part-x/romtables/x.search.log", "a killed run left it")
                self.assertNotIn(out, appimage.git("ls-files", "--others", "--exclude-standard", repo=self.folder))
        # The logs would go through this link into a folder that git sees.
        self.out = self.folder / "build/linked"
        self.out.mkdir()
        (self.folder / "seen").mkdir()
        (self.out / "romtables").symlink_to("../../seen")
        with mock.patch.object(appimage, "REPO", self.folder), \
                self.assertRaisesRegex(romequal.Stop, "romtables is a link"):
            self.run_main(check=self.search())
        self.assertEqual(list((self.folder / "seen").iterdir()), [])

    def test_a_file_that_the_list_does_not_name_stays(self):
        self.run_main()
        self.rom = self.write("out/Sloprano64.AppDir/my own.z64", "the ROM of the player")
        for words in (), ("--rom", self.folder / "rom.z64"):
            with self.subTest(words), self.assertRaisesRegex(romequal.Stop, "Sloprano64.AppDir"):
                self.run_main(*words)
            self.assertTrue(self.rom.is_file(), "the ROM is gone")
        self.assertTrue((self.appdir / "AppRun").is_file())

    def test_an_input_at_the_path_of_an_output_stays(self):
        self.run_main()
        for name in ("Sloprano64.AppDir/AppRun", self.MADE[0], self.MADE[1]):
            self.rom = self.write(f"out/{name}", "the ROM of the player")
            with self.subTest(name), self.assertRaisesRegex(romequal.Stop, "is an input"):
                self.run_main()
            self.assertEqual(self.rom.read_text(), "the ROM of the player")

    def test_an_output_in_the_extract_stops(self):
        self.write("assets/rzip/a.bin", "a")
        self.out = self.folder / "assets/rzip"
        with self.assertRaisesRegex(romequal.Stop, "is an input"):
            self.run_main()
        self.assertEqual(self.names(), ["a.bin"])

    def test_a_stopped_run_leaves_no_new_appimage_and_keeps_the_old_appdir(self):
        self.run_main()
        self.write("out/Sloprano64.AppDir/AppRun", "old")

        def check(*args):
            raise romequal.Stop("a check stopped")
        with self.assertRaisesRegex(romequal.Stop, "a check stopped"):
            self.run_main(check=check)
        self.assertEqual(self.names(), self.MADE[2:])
        self.assertEqual((self.appdir / "AppRun").read_text(), "old")

    LOGS = ("conker-play.search.log", "conker.search.log")

    def search(self, stop=False):
        """A stand-in for check() that writes the logs of the release search, as romrelease.keep() does."""
        def check(folder, files, args, settings, runtime, commit):
            self.assertNotEqual(args.out.resolve(), self.out.resolve(), "the search writes straight into --out")
            for name in self.LOGS:
                (args.out / "romtables").mkdir(parents=True, exist_ok=True)
                (args.out / "romtables" / name).write_text("new")
            if stop:
                raise romequal.Stop("the search found a run")
        return check

    def test_the_logs_of_the_search_come_to_their_place_also_from_a_stopped_run(self):
        self.write("out/romtables/another file", "stays")
        for stop in False, True:
            self.write(f"out/romtables/{self.LOGS[0]}", "old")
            with self.subTest(stop=stop), \
                    self.assertRaisesRegex(romequal.Stop, "found a run") if stop else contextlib.nullcontext():
                self.run_main(check=self.search(stop))
            self.assertEqual({p.name: p.read_text() for p in (self.out / "romtables").iterdir()},
                             {"another file": "stays", **dict.fromkeys(self.LOGS, "new")})
        self.assertEqual(self.names(), ["Sloprano64.AppDir", "romtables"])

    def test_a_rom_at_the_place_of_a_log_stays(self):
        (self.out / "romtables").mkdir(parents=True)
        for words in (), ("--check", self.folder / "AppDir"):
            for name in self.LOGS:
                log = self.out / "romtables" / name
                os.link(self.rom, log)
                with self.subTest(name, words=words), self.assertRaisesRegex(romequal.Stop, "is an input"):
                    self.run_main(*words, check=self.search())
                self.assertEqual((self.rom.read_text(), log.read_text()), ("the ROM of the player",) * 2)
                log.unlink()

    def test_a_check_writes_only_its_logs_and_never_into_the_checked_folder(self):
        checked = self.write("AppDir/AppRun", "x").parent
        for out in checked, checked / "usr/new":
            self.out = out
            with self.subTest(out), self.assertRaisesRegex(romequal.Stop, "is an input"):
                self.run_main("--check", checked, check=self.search())
            self.assertEqual([p.name for p in checked.rglob("*")], ["AppRun"])
        self.out = self.folder / "out"
        self.write("out/Sloprano64.AppDir/my own.z64", "stays")  # a check deletes no AppDir, so this file is no problem
        self.run_main("--check", checked, check=self.search())
        self.assertEqual(self.names(), ["Sloprano64.AppDir", "romtables"])
        self.assertEqual(sorted(p.name for p in (self.out / "romtables").iterdir()), list(self.LOGS))

    def test_the_logs_of_the_release_build_stay(self):
        # release/build.sh keeps logs with the same names in port/build/release/romtables.
        log = self.write("release/romtables/conker.search.log", "the log of the build")
        self.out = self.folder / "release"
        with self.assertRaisesRegex(romequal.Stop, "is an input"):
            self.run_main()
        self.assertEqual(log.read_text(), "the log of the build")

    def test_a_build_that_runs_at_the_same_time_stops(self):
        self.write("release/build.lock", "")
        with open(self.folder / "release/build.lock") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            with self.assertRaisesRegex(romequal.Stop, "a build runs"):
                self.run_main()


class Release(Folder):
    def test_the_inputs_of_each_build(self):
        changed = ["port/package/appimage.py", "port/tests/test_appimage.py", "port/package/linux/NOTICE.txt",
                   "port/package/release/build.sh", "port/package/release/sdl2-example.patch", "port/src/platform/main.c",
                   "port/package/romtables.py", "port/launcher/play/play.cpp", "port/launcher/README.md",
                   "port/launcher/play/tests/play_unit.cpp", "port/front/menu.cpp", "conker/src/a.c",
                   "port/package/icon/sloprano64.rc", "port/package/linux/launcher.sh",
                   "port/package/linux/runtime-source/build.sh"]
        self.assertEqual(appimage.build_inputs("", changed),
                         ["port/package/release/build.sh", "port/package/release/sdl2-example.patch", "port/src/platform/main.c",
                          "port/package/romtables.py", "port/front/menu.cpp", "conker/src/a.c",
                          "port/package/icon/sloprano64.rc"])
        self.assertEqual(appimage.build_inputs("launcher/", changed),
                         ["port/package/release/sdl2-example.patch", "port/launcher/play/play.cpp",
                          "port/front/menu.cpp", "port/package/icon/sloprano64.rc", "port/package/linux/launcher.sh"])
        self.assertEqual(appimage.build_inputs("runtime/", changed), ["port/package/linux/runtime-source/build.sh"])
        self.assertEqual(appimage.build_inputs("", ["a new folder/file.c"]), ["a new folder/file.c"])
        # A new set of patches of RT64 needs a new library, so a package cannot hold one of an older set.
        rt64 = ["port/rt64/patches/01-microcode.patch", "port/rt64/patches/99-new.patch", "port/rt64/build.sh"]
        self.assertEqual(appimage.build_inputs("", rt64), rt64)

    def test_the_manifest_must_hold_the_programs_and_a_clean_commit(self):
        self.write("MANIFEST.txt", "image x y\ncommit abc (with local changes)\n" + "0" * 64 + " 1 strict/conker\n")
        with self.assertRaisesRegex(romequal.Stop, "tree with changes"):
            appimage.read_manifest(self.folder / "MANIFEST.txt")
        with self.assertRaisesRegex(romequal.Stop, "missing"):
            appimage.read_manifest(self.folder / "none/MANIFEST.txt")

    def test_a_changed_program_or_an_old_build_stops(self):
        def git(*args):
            return subprocess.run(["git", "-C", self.folder, "-c", "user.email=t@example.invalid", "-c",
                                   "user.name=t", *args], check=True, capture_output=True, text=True).stdout.strip()

        def built(build, **programs):
            for name, data in programs.items():
                self.write(f"out/{build}{name}", data)
            self.write(f"out/{build}MANIFEST.txt", f"commit {head}\n" + "".join(
                f"{hashlib.sha256(data).hexdigest()} {len(data)} {name}\n" for name, data in programs.items()))
        git("init", "-q", "-b", "main")
        self.write(".gitignore", "out/\n")
        self.write("port/launcher/a.cpp", "x")
        self.write("port/package/linux/runtime.sh", "x")
        git("add", "-A")
        git("commit", "-q", "-m", "base")
        head = git("rev-parse", "HEAD")
        built("launcher/", sloprano64=b"launcher")
        built("runtime/", **{appimage.RUNTIME: b"runtime"})
        files = {"usr/lib/sloprano64/sloprano64": "out/launcher/sloprano64"}

        def check():
            appimage.check_builds(files, release=self.folder / "out", repo=self.folder)
        check()
        self.write("README.md", "a change that is no input")
        check()
        self.write("port/launcher/a.cpp", "y")
        with self.assertRaisesRegex(romequal.Stop, r"sloprano64: built at .*port/launcher/a\.cpp"):
            check()
        self.write("port/launcher/a.cpp", "x")
        self.write("port/launcher/new.cpp", "a new file that git does not know")
        with self.assertRaisesRegex(romequal.Stop, r"new\.cpp"):
            check()
        (self.folder / "port/launcher/new.cpp").unlink()
        self.write(f"out/runtime/{appimage.RUNTIME}", b"another")
        with self.assertRaisesRegex(romequal.Stop, "is not the program"):
            check()

    def test_the_programs_for_the_variable_search_need_a_row_of_the_manifest(self):
        # A wrong map makes the search skip a table of the game.
        subprocess.run(["git", "init", "-q", "-b", "main", self.folder], check=True)
        self.write(".gitignore", "out/\n")
        subprocess.run(["git", "-C", self.folder, "add", "-A"], check=True)
        subprocess.run(["git", "-C", self.folder, "-c", "user.email=t@example.invalid", "-c", "user.name=t", "commit",
                        "-q", "-m", "base"], check=True)
        head = subprocess.run(["git", "-C", self.folder, "rev-parse", "HEAD"], check=True, capture_output=True,
                              text=True).stdout.strip()
        programs = [*appimage.GAME.values(), *(f"{p}-built" for p in appimage.GAME.values()), "strict/conker.map"]

        def manifest(build, names):
            rows = [f"{hashlib.sha256((self.folder / 'out' / build / n).read_bytes()).hexdigest()} 1 {n}"
                    for n in names]
            self.write(f"out/{build}MANIFEST.txt", "\n".join([f"commit {head}", *rows]) + "\n")
        for name in programs:
            self.write(f"out/{name}", name)
        self.write(f"out/runtime/{appimage.RUNTIME}", "runtime")
        manifest("", programs)
        manifest("runtime/", [appimage.RUNTIME])

        def check():
            appimage.check_builds({n: f"out/{s}" for n, s in appimage.GAME.items()}, release=self.folder / "out",
                                  repo=self.folder)
        check()
        self.write("out/strict/conker.map", "a map of another build")
        with self.assertRaisesRegex(romequal.Stop, "conker.map .*is not the program"):
            check()
        manifest("", programs[:-1])  # a manifest of an older build.sh
        with self.assertRaisesRegex(romequal.Stop, "conker.map .*is not the program"):
            check()

    def test_a_manifest_that_names_a_program_twice_stops(self):
        self.write("MANIFEST.txt", "commit abc\n" + "".join(c * 64 + " 1 strict/conker\n" for c in "01"))
        with self.assertRaisesRegex(romequal.Stop, "twice"):
            appimage.read_manifest(self.folder / "MANIFEST.txt")

    def test_a_release_takes_no_test_rows(self):
        text = (PORT / "package/appimage.py").read_text()
        self.assertIn('if settings["release"] and args.test_rows', text)
        self.assertFalse((PORT / "package/known-tables-linux.tsv").exists())  # no list for Linux

    def test_each_program_of_the_appdir_is_the_one_of_its_own_manifest_row(self):
        lib = "usr/lib/sloprano64/"
        files = {"AppRun": "x", lib + "sloprano64": "out/launcher/sloprano64", lib + "presenter": "out/front/presenter",
                 lib + "conker": "out/strict/conker", "usr/lib/libconker-gpu.so": "out/rt64/libconker-gpu.so"}
        programs = {n: b"\x7fELF " + n.encode() for n in files if n != "AppRun"}

        def manifest(build):
            inside = {s[len(f"out/{build}"):]: n for n, s in files.items()
                      if n in programs and s.startswith("out/launcher/") == bool(build)}
            self.write(f"out/{build}MANIFEST.txt", "commit abc\n" + "".join(
                f"{hashlib.sha256(programs[n]).hexdigest()} 1 {program}\n" for program, n in inside.items()))

        def check(**staged):
            self.write("AppDir/AppRun", "#!/bin/sh\n", 0o755)
            for name, data in {**programs, **{lib + n: d for n, d in staged.items()}}.items():
                self.write(f"AppDir/{name}", data, 0o755)
            others = {name: mock.DEFAULT for name in (
                "check_desktop", "check_licenses", "check_symbols", "check_game_programs", "check_game_data",
                "check_contents", "check_runtime_licenses")}
            with mock.patch.multiple(appimage, **others, RELEASE=self.folder / "out", REPO=self.folder,
                                     check_parts=lambda *a: {}, machine_patterns=lambda *a: []), \
                    mock.patch.object(romequal, "release_index"), mock.patch("builtins.print"):
                appimage.check(self.folder / "AppDir", files, mock.Mock(test_rows=None), TEST, b"runtime", "abc123def")
        manifest("")
        manifest("launcher/")
        check()
        launcher, presenter = programs[lib + "sloprano64"], programs[lib + "presenter"]
        for staged in ({"sloprano64": presenter, "presenter": launcher}, {"conker": b"\x7fELF of an older build"}):
            with self.subTest(list(staged)), self.assertRaisesRegex(romequal.Stop, "is not the program .*MANIFEST.txt"):
                check(**staged)

    def packed(self, runtime=b"", **changed):
        """An AppImage with its source archive, as runtime.sh and appimage.py make them, with stand-in sources. The
        folder recipe stands for port/package/linux/runtime-source, with the hashes of the stand-in sources."""
        for path in (PORT / "package/linux/runtime-source").iterdir():
            self.write(f"sources/{path.name}", path.read_bytes())
            self.write(f"recipe/{path.name}", path.read_bytes())
        texts = b"\0" + b"20251108-without-zstd\0" + b"3.15.0\0" + b"squashfuse 0.5.2\0"
        elf = bytearray(make_elf([], [(".rodata", 0x1000, texts + runtime)]))
        elf[8:11] = b"AI\x02"
        parts = {"type2-runtime-20251108.tar.gz": b"a", "fuse-3.15.0.tar.xz": b"b", "squashfuse-0.5.2.tar.gz": b"c"}

        def sums():
            return "".join(f"{hashlib.sha256(d).hexdigest()}  {n}\n" for n, d in parts.items())
        self.write("recipe/SHA256SUMS", sums())
        parts = {name: parts.get(name) or b"d" for name in changed.pop("archives", parts)}
        files = {**parts, "SHA256SUMS": sums(),
                 "RUNTIME-SHA256": f"{hashlib.sha256(elf).hexdigest()}  {appimage.RUNTIME}\n",
                 **changed}
        for name, data in files.items():
            self.write(f"sources/{name}", data)
        image = self.write("S-1-x86_64.AppImage", appimage.join(bytes(elf), Join.SQUASHFS))
        appimage.source_archive(self.folder / "sources", self.folder / "S-1-runtime-source.tar", 1000)
        return image

    def check_source(self, image):
        with mock.patch.object(appimage, "RUNTIME_SOURCE", self.folder / "recipe", create=True), \
                mock.patch("builtins.print"):
            appimage.check_source(image)

    def test_the_source_archive_must_be_there_and_be_that_of_the_runtime(self):
        # libfuse has the LGPL 2.1.
        self.check_source(self.packed())
        (self.folder / "S-1-runtime-source.tar").unlink()
        with self.assertRaisesRegex(romequal.Stop, "S-1-runtime-source.tar is missing"):
            self.check_source(self.folder / "S-1-x86_64.AppImage")
        other, kernel, fuse = "RUNTIME-SHA256", "type2-runtime-20251108.tar.gz", "fuse-3.15.0.tar.xz"
        for stop, changed in (
                ("the source of another runtime", {other: "0" * 64 + "  runtime-x86_64\n"}),
                ("fuse 3.16.0, and the runtime .* another version",
                 {"archives": [kernel, "fuse-3.16.0.tar.xz", "squashfuse-0.5.2.tar.gz"]}),
                ("must hold", {"archives": [kernel, "squashfuse-0.5.2.tar.gz"]}),
                ("must hold", {"main.c": "a file of the port"}),
                # The archive must be enough to build the runtime again.
                ("one source archive of each", {"archives": [kernel, fuse, "fuse-3.15.0.tar.gz"]}),
                ("SHA256SUMS is not the file", {"archives": [kernel, fuse, "squashfuse-0.5.2.tar.xz"]}),
                ("extracted-folder.patch is not the file", {"extracted-folder.patch": ""}),
                ("build.sh is not the file", {"build.sh": "exit 1\n"}),
                ("Containerfile is not the file", {"Containerfile": "FROM scratch\n"}),
                ("README.txt is not the file", {"README.txt": "nothing"})):
            with self.subTest(stop, changed=changed), self.assertRaisesRegex(romequal.Stop, stop):
                self.setUp()
                self.check_source(self.packed(**changed))

    def test_a_changed_source_stops(self):
        image = self.packed()
        self.write("sources/fuse-3.15.0.tar.xz", "changed")
        appimage.source_archive(self.folder / "sources", self.folder / "S-1-runtime-source.tar", 1000)
        with self.assertRaisesRegex(romequal.Stop, "not the file that SHA256SUMS names"):
            self.check_source(image)

    def test_the_source_archive_is_the_same_each_time(self):
        self.write("sources/b.txt", "b")
        self.write("sources/a.txt", "a")
        first, second = self.folder / "x/S-source.tar", self.folder / "y/S-source.tar"
        for out in first, second:
            out.parent.mkdir()
            appimage.source_archive(self.folder / "sources", out, 1000)
            os.utime(self.folder / "sources/a.txt", (5, 5))
        self.assertEqual(first.read_bytes(), second.read_bytes())
        with tarfile.open(first) as tar:
            self.assertEqual(tar.getnames(), ["S-source/a.txt", "S-source/b.txt"])


class GameData(Folder):
    """check_game_data with an index of stand-in game bytes."""

    RUN = bytes((i * 37 + 11) % 251 for i in range(200))

    def index(self):
        index = romequal.new_index(overlaps=True)
        index.add("stand-in", self.RUN)
        return index

    def check(self, runtime=b"\x7fELF runtime", **files):
        for name, data in files.items():
            self.write(name, data)
        appimage.check_game_data(self.folder, {n: "x" for n in files}, runtime, self.index(), set())

    def test_a_run_in_a_program_a_picture_or_the_runtime_stops(self):
        self.check(program=b"\x7fELF" + bytes(300), **{"icon.png": b"\x89PNG" + bytes(100)})
        for files in (dict(program=b"\x7fELF" + self.RUN), {"icon.png": b"\x89PNG" + self.RUN},
                      dict(runtime=b"\x7fELF" + self.RUN)):
            with self.subTest(list(files)), self.assertRaises(romequal.Stop):
                self.check(**files)


class StartTest(Folder):
    """appimage_test.py deletes only what it made itself."""

    def run_main(self, problems):
        def all_cases(system):
            system.report("a stand-in case", problems)
        self.write("S.AppImage", "an AppImage")
        words = ["appimage_test.py", str(self.folder / "S.AppImage"), "--rom", str(self.folder / "rom"), "--work",
                 str(self.folder / "work"), "--where", "host"]
        with mock.patch.object(sys, "argv", words), mock.patch.object(appimage_test.Host, "all", all_cases), \
                mock.patch.dict(os.environ), mock.patch("builtins.print"), self.assertRaises(SystemExit) as end:
            appimage_test.main()
        return end.exception.code

    def test_a_folder_that_the_test_did_not_make_stays(self):
        precious = self.write("work/host/precious", "do not delete")
        self.assertEqual(self.run_main([]), 0)
        self.assertTrue(precious.is_file(), "the test deleted a file that is not its own")
        self.assertEqual([p.name for p in (self.folder / "work").iterdir()], ["host"])  # a good run leaves nothing

    def shell(self, script, *words):
        path = f"{self.folder}/bin:{os.environ['PATH']}"
        return subprocess.run(["sh", "-c", script, "sh", *words], cwd=self.folder / "app", capture_output=True,
                              env={**os.environ, "TMPDIR": str(self.folder / "tmp"), "PATH": path}, text=True,
                              timeout=60)

    def test_a_start_that_prints_its_usage_and_fails_is_no_good_start(self):
        (self.folder / "tmp").mkdir()
        script = appimage_test.UNPACKING.replace("seq 20", "seq 2")
        for status, rounds in (0, 2), (1, 0):
            app = self.write("app/S.AppImage", f"#!/bin/sh\necho usage: x\nexit {status}\n", 0o755)
            self.assertIn(f"test: {rounds} rounds with six good starts", self.shell(script, str(app)).stdout)

    def test_ldd_must_end_without_an_error(self):
        self.write("app/program", b"\x7fELF")
        for text, status, good in (("libc.so.6 => /lib", 0, True), ("a new kind of error", 1, False),
                                   ("libx.so.1 => not found", 0, False)):
            self.write("bin/ldd", f"#!/bin/sh\necho '{text}'\nexit {status}\n", 0o755)
            run = self.shell(appimage_test.LDD)
            with self.subTest(text):
                self.assertEqual((run.returncode == 0, "PASS ./program" in run.stdout), (good, good), run.stdout)

    def test_a_start_on_this_machine_gets_no_variable_of_the_caller(self):
        # CONKER_NATIVE, for example, names another game than the packaged one.
        self.write("S.AppImage", "an AppImage")
        host = appimage_test.Host("host", self.folder / "work", self.folder / "S.AppImage", self.folder / "rom", None)
        names = ("CONKER_PLAY", "CONKER_NATIVE", "CONKER_NATIVE_RT64", "CONKER_RT64", "CONKER_ROM", "PORT_REALTIME",
                 "SLOPRANO64_FOLDER", "LD_LIBRARY_PATH", "LD_PRELOAD", "DISPLAY", "WAYLAND_DISPLAY", "A_NEW_NAME")
        with mock.patch.dict(os.environ, dict.fromkeys(names, "/nowhere")):
            text = host.run(["/usr/bin/env", "-0"], False, MORE="yes")[1]
        found = dict(line.split("=", 1) for line in text.split("\0")[:-1])
        self.assertEqual(found, {**host.env(), "PATH": f"{host.work}/fakebin:{appimage_test.PATH}", "MORE": "yes"})

    def test_the_lines_of_a_container_keep_their_order(self):
        # podman reads stdout and stderr of a container from two pipes. This stand-in gives all of stdout first.
        self.write("S.AppImage", "an AppImage")
        self.write("bin/podman", f"""#!{sys.executable}
import subprocess, sys
if sys.argv[1] == "run":
    image = next(i for i, word in enumerate(sys.argv) if word.startswith("conker-appimage-smoke:"))
    run = subprocess.run(sys.argv[image + 1:], capture_output=True)
    sys.stdout.buffer.write(run.stdout + run.stderr)
    sys.exit(run.returncode)
""", 0o755)
        script = "printf 'fwrite error:' >&2; echo ' No space' >&2; echo 'test: it stopped'; echo end >&2; exit 3"
        with mock.patch.dict(os.environ, PATH=f"{self.folder}/bin:{os.environ['PATH']}"):
            debian = appimage_test.Container("debian-12", self.folder / "work", self.folder / "S.AppImage",
                                             self.folder / "rom", None)
            self.assertEqual(debian.run(["sh", "-c", script], False),
                             (3, "fwrite error: No space\ntest: it stopped\nend\n"))

    def test_a_start_that_takes_too_long_ends_with_all_its_programs(self):
        self.write("S.AppImage", "an AppImage")
        host = appimage_test.Host("host", self.folder / "work", self.folder / "S.AppImage", self.folder / "rom", None)
        status, text = host.run(["sh", "-c", "sleep 60 & echo $!; wait"], False, timeout=1)
        self.assertLess(status, 0)
        child = Path("/proc", text.split()[0])
        for _ in range(50):
            if not child.exists():
                break
            time.sleep(0.1)
        try:
            self.assertFalse(child.exists(), "a program of the start still runs")
        finally:
            if child.exists():
                os.kill(int(child.name), 9)

    # A start with the unpacked folder, as the patched runtime makes it. LOCK=no: it takes no care of the lock.
    # LOCK=late: it waits, but it deletes a file first.
    START = '''#!{python}
import fcntl, os, shutil, sys, time
folder, lock = os.environ["TMPDIR"] + "/appimage_extracted_x", os.environ["LOCK"]
if os.path.islink(folder):
    sys.exit(folder + " is not a folder of your own.")
program = folder + "/usr/lib/sloprano64/sloprano64"
if os.path.isdir(folder) and lock != "no":
    if lock == "late" and not os.path.exists(folder + "/.unpacked"):
        os.remove(program)
    number = os.open(folder, os.O_RDONLY)
    while True:
        try:
            fcntl.flock(number, fcntl.LOCK_EX | fcntl.LOCK_NB)
            break
        except BlockingIOError:
            time.sleep(0.02)
shutil.rmtree(folder, ignore_errors=True)
os.makedirs(os.path.dirname(program))
for name in program, folder + "/AppRun", folder + "/.unpacked":
    open(name, "w").write("whole")
print("usage: x")
if "NO_CLEANUP" not in os.environ:
    shutil.rmtree(folder)
'''

    def test_the_case_of_an_unfinished_folder_needs_a_start_that_waits_for_the_lock(self):
        app = self.write("app/S.AppImage", self.START.replace("{python}", sys.executable), 0o755)
        (self.folder / "tmp").mkdir()
        for lock, flock, good in (("yes", True, True), ("no", True, False), ("late", True, False),
                                  ("yes", False, False)):
            if not flock:
                self.write("bin/flock", "#!/bin/sh\nexit 1\n", 0o755)
            with mock.patch.dict(os.environ, LOCK=lock), self.subTest(lock=lock, flock=flock):
                text = self.shell(appimage_test.UNFINISHED.replace("seq 200", "seq 20"), str(app)).stdout
                self.assertEqual(all(re.search(p, text, re.M) for p in appimage_test.UNFINISHED_LINES), good, text)
                self.assertIn("test: stopped at a link", text)
                self.assertEqual(list((self.folder / "tmp").iterdir()), [])

    def test_each_start_needs_its_own_whole_log(self):
        self.write("S.AppImage", "an AppImage")
        start = 'mkdir -p "$XDG_STATE_HOME/sloprano64/logs"; echo "$2" > "$XDG_STATE_HOME/sloprano64/logs/$1.txt"'
        whole, cut = ("2026-1", "Exit status 0"), ("2026-2", "ROM: x")
        for logs, good in (((whole, ("2026-2", "Exit status 1")), True), ((whole,), False), ((whole, cut), False),
                           ((whole, whole), False), ((), False)):
            host = appimage_test.Host("host", self.folder / "work", self.folder / "S.AppImage", self.folder / "rom",
                                      None)
            with mock.patch("builtins.print"):
                for number in range(2):
                    host.run(["sh", "-c", start, "sh", *logs[number]] if number < len(logs) else ["true"], False)
                host.left_cases()
            line = next(r for r in host.results if "each start has a log" in r)
            with self.subTest(logs):
                self.assertEqual(line.endswith(": PASS"), good, line)

    def test_a_run_with_a_failure_keeps_its_own_folder(self):
        self.assertEqual(self.run_main(["wrong"]), 1)
        left = list((self.folder / "work").iterdir())
        self.assertEqual(len(left), 1)
        self.assertIn("a stand-in case: FAIL wrong", (left[0] / "output.txt").read_text())


class GameSlot(unittest.TestCase):
    """The game counter of appimage_test.py (CONKER_GATE_TOOLS)."""

    def test_without_the_variable_nothing_waits(self):
        with mock.patch.object(appimage_test, "GATE", None), mock.patch("time.sleep", side_effect=AssertionError):
            appimage_test.wait_for_game_slot()

    def test_a_folder_without_the_counter_stops(self):
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(appimage_test, "GATE", folder), \
                self.assertRaisesRegex(SystemExit, "CONKER_GATE_TOOLS names .*, which has no program games.sh"):
            appimage_test.wait_for_game_slot()

    def test_it_waits_for_the_count_and_the_files(self):
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(appimage_test, "GATE", folder):
            counter, flag = Path(folder, "games.sh"), Path(folder, "GATE-WAITING")
            counter.write_text("#!/bin/sh\necho 99\n")
            counter.chmod(0o755)
            flag.touch()

            def next_state(_):
                if flag.exists():
                    flag.unlink()
                else:
                    counter.write_text("#!/bin/sh\necho 0\n")
            with mock.patch("time.sleep", side_effect=next_state) as sleep:
                appimage_test.wait_for_game_slot()
            self.assertEqual(sleep.call_count, 2)


if __name__ == "__main__":
    unittest.main()
