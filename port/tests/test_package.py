"""The Windows package scripts (port/package), without the builds, the ROM and Wine."""
import hashlib
import io
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
from unittest.mock import patch

PORT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(PORT / "package"), str(PORT / "tools"), str(PORT / "oracle")]
import start
import windows

# The files that give the build key of conker-gpu.dll, with one patch, and the scripts that make it.
RT64_BUILD = ("rt64/build.sh", "rt64/build-windows.sh", "rt64/patches.sh", "rt64/plume-stencil.patch",
              "rt64/Containerfile", "rt64/rt64-windows.patch", "toolchain/windows/Containerfile",
              "toolchain/windows/x86_64-w64-mingw32.cmake", "rt64/patches/01-microcode.patch")
TABLE = bytes(i * 7 % 251 for i in range(400))


class Package(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def write(self, **files):
        for name, data in files.items():
            (self.folder / name).write_bytes(data)

    def test_the_list_and_its_sources(self):
        files = windows.read_list()
        for name, source in files.items():
            if not source.startswith(("version:", "license:", "port/build/")):
                self.assertTrue((windows.REPO / source).is_file(), source)
            self.assertNotRegex(name.lower(), r"\.(z64|n64|v64|eep|orc|bmp|png|wav)$")

    def test_a_missing_and_an_extra_file_stop(self):
        files = {"a.txt": "x", "b.txt": "y"}
        self.write(**{"a.txt": b"", "b.txt": b""})
        windows.check_names(self.folder, files)
        self.write(**{"game.z64": b""})
        with self.assertRaisesRegex(windows.Stop, "not in the list: game.z64"):
            windows.check_names(self.folder, files)
        (self.folder / "a.txt").unlink()
        with self.assertRaisesRegex(windows.Stop, "missing: a.txt"):
            windows.check_names(self.folder, files)
        with self.assertRaisesRegex(windows.Stop, "missing .*no/such/file"):
            windows.make(self.folder / "new", {"c.exe": "no/such/file"}, "0",
                         windows.romequal.release_settings())

    def test_an_old_program_stops(self):
        gpu = self.folder / "port/build/rt64/windows-1/obj"
        gpu.mkdir(parents=True)
        (gpu / "conker-gpu.dll").write_bytes(b"")
        (gpu.parent / "conker-gpu.stamp").write_text(f"1 {hashlib.sha256(b'').hexdigest()}\n")
        (self.folder / "port/build/rt64/conker-gpu.dll").symlink_to("windows-1/obj/conker-gpu.dll")

        def build(old):
            def run(command, **_):
                if command[-1] == "--folder":
                    return windows.subprocess.CompletedProcess(command, 0, f"{gpu.parent}\n")
                text = "[1/1] Linking" if command[-1] == old else "ninja: no work to do."
                return windows.subprocess.CompletedProcess(command, 0, text)
            return patch.object(windows.subprocess, "run", run)
        with build(None):
            windows.check_fresh(self.folder)
        # windows.py builds the game programs itself, with PORT_ROM_TABLES (build_release).
        for name in "conker-gpu", "presenter", "sloprano64":
            with self.subTest(name), build(name), self.assertRaisesRegex(windows.Stop, f"^{name} was older"):
                windows.check_fresh(self.folder)

    def test_a_gpu_library_of_other_patches_stops(self):
        """Ninja finds no work in the folder of an older set of patches, and a link map and the times of the files can fit
        an older library too. So the stamp of build-windows.sh decides, for the build and for the bytes in a package."""
        for name in RT64_BUILD:
            copy = self.folder / "port" / name
            copy.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(PORT / name, copy)
        real = subprocess.run
        script = (PORT / "rt64/build-windows.sh").read_text()
        stamp = script[script.index("\nsum=$(sha256sum"):]  # the last lines of the script
        library = self.folder / "port/build/rt64/conker-gpu.dll"
        package = self.folder / "package"
        package.mkdir()

        def run(command, **options):
            if command[-1] == "--folder":
                return real(command, **options)
            return subprocess.CompletedProcess(command, 0, "ninja: no work to do.")

        def build():
            """As the end of build-windows.sh. Each build has a library of its own."""
            folder = Path(real([self.folder / "port/rt64/build-windows.sh", "--folder"], check=True,
                               capture_output=True, text=True).stdout.strip())
            (folder / "obj").mkdir(parents=True)
            (folder / "obj/conker-gpu.dll").write_bytes(folder.name.encode())
            real(["bash", "-euc", stamp], check=True,
                 env={**os.environ, "work": str(folder), "win_key": folder.name.removeprefix("windows-")})
            library.unlink(missing_ok=True)
            library.symlink_to(f"{folder.name}/obj/conker-gpu.dll")
            return folder

        def check_package():
            """windows.py --check, up to the step after the one for the library."""
            windows.check(package, {"conker-gpu.dll": "port/build/rt64/conker-gpu.dll"}, None, None)

        def refused():
            (package / "conker-gpu.dll").write_bytes(library.read_bytes())
            for check in lambda: windows.check_fresh(self.folder), check_package:
                with self.assertRaisesRegex(windows.Stop, "^conker-gpu.dll is not the library of"):
                    check()

        def accepted():
            windows.check_fresh(self.folder)
            (package / "conker-gpu.dll").write_bytes(library.read_bytes())
            with self.assertRaisesRegex(windows.Stop, "^the next step"):
                check_package()

        with patch.object(windows.subprocess, "run", run), \
                patch.multiple(windows, REPO=self.folder, check_link_time=mock.DEFAULT, check_licenses=mock.DEFAULT,
                               check_sun=mock.Mock(side_effect=windows.Stop("the next step"))):
            old = build()
            accepted()
            for name in "rt64/patches/02-new.patch", "rt64/patches/01-microcode.patch", "rt64/rt64-windows.patch":
                with self.subTest(name):
                    with (self.folder / "port" / name).open("a") as file:
                        file.write("changed\n")
                    refused()
                    new = build()
                    accepted()
            with self.subTest("a copy of the old library through the link"):
                shutil.copyfile(old / "obj/conker-gpu.dll", library)
                self.assertTrue(library.is_symlink())
                refused()
            with self.subTest("the folder of this checkout is a link to the old folder"):
                shutil.rmtree(new)
                new.symlink_to(old.name)
                refused()
            new.unlink()
            build()
            accepted()
            with self.subTest("a build that stopped"):
                (new / "conker-gpu.stamp").unlink()
                refused()

    def test_the_build_stamps_only_a_library_that_it_linked(self):
        """build-windows.sh with a stand-in for the compiler container. A folder of another key behind a link, or a DLL
        that is there already, must not get the stamp of the current key."""
        port = self.folder / "port"
        for name in RT64_BUILD:
            (port / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(PORT / name, port / name)
        linked = 'cd "$(dirname "$0")/../../build/rt64"/windows-*/obj && [[ ! -e conker-gpu.dll ]] && '
        container = port / "toolchain/windows/run.sh"

        def build(command):
            container.write_text(f"#!/usr/bin/env bash\n{command}\n")
            container.chmod(0o755)
            return subprocess.run([port / "rt64/build-windows.sh"], capture_output=True, text=True)

        folder = Path(subprocess.run([port / "rt64/build-windows.sh", "--folder"], check=True, capture_output=True,
                                     text=True).stdout.strip())
        pin = re.search(r"^pin=(\w+)$", (PORT / "rt64/build.sh").read_text(), re.M)[1]
        key = subprocess.run([port / "rt64/patches.sh", "key"], check=True, capture_output=True, text=True).stdout.strip()
        linux, library, stamp = folder.parent / f"{pin}-{key}", folder / "obj/conker-gpu.dll", folder / "conker-gpu.stamp"
        for path in linux / "src", folder / "src", folder / "obj":
            path.mkdir(parents=True)
        for path in linux / "prepared", folder / "prepared", library, stamp:
            path.write_text("old")
        self.assertNotEqual(build("exit 1").returncode, 0)
        self.assertFalse(library.exists() or stamp.exists())
        library.write_text("old")
        result = build(linked + "printf new > conker-gpu.dll")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(stamp.read_text().split(), [folder.name.removeprefix("windows-"), hashlib.sha256(b"new").hexdigest()])
        for path in folder, folder / "src", folder / "obj", linux, linux / "src":
            with self.subTest(path=path):
                other = path.with_name("other")
                path.rename(other)
                path.symlink_to("other")
                result = build("exit 0")
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertIn(f"{path} is a link", result.stderr)
                path.unlink()
                other.rename(path)

    def test_paths_of_this_machine_stop(self):
        patterns = windows.machine_patterns([Path("/home/some one/work")], "someone")
        good = b"C:\\home\\other\\x.c /home/some/one someone's notice\0" + "/home/other".encode("utf-16-le")
        windows.check_machine("good", good, patterns)
        for path in ("/home/some one/work/a.c", r"Z:\home\some one\work\a.c", r"\\home\\some one\\work\\a.c",
                     r"\HOME\Some One\Work", "/mnt/someone/x"):
            for form in (path.encode(), b"\1" + path.encode("utf-16-le"), b"\1\2" + path.encode("utf-16-le")):
                with self.subTest(form=form), self.assertRaisesRegex(windows.Stop, "holds"):
                    windows.check_machine("bad", b"\xff\0\xfe" + form + b"\0\0", patterns)

    def test_only_listed_runs_of_game_data_pass(self):
        index = windows.gamedatacheck.Index()
        index.add("game data", TABLE)
        index.add("game data in 2-byte words", windows.swapped(TABLE, 2))
        files = {"p/a.exe": "port/build/a.exe", "notes.txt": "x"}
        (self.folder / "p").mkdir()

        def check(program, known, notes=b"text\n"):
            (self.folder / "p/a.exe").write_bytes(b"MZ\0" + program)
            self.write(**{"notes.txt": notes})
            with patch("sys.stdout", io.StringIO()):
                windows.check_game_data(self.folder, files, index, known)

        check(b"own data", set())
        check(TABLE[:62], set())  # below the limit
        # The bytes before the copy differ, so the run is exactly the copy.
        for run in TABLE[64:200], windows.swapped(TABLE, 2)[64:200]:
            row = "a.exe", windows.short(run), len(run)
            check(run, {row})
            with self.assertRaisesRegex(windows.Stop, "does not list them"):
                check(run, set())
        with self.assertRaisesRegex(windows.Stop, "that no program holds"):
            check(b"own data", {row})
        with self.assertRaisesRegex(windows.Stop, "binary"):
            check(b"own data", set(), b"\0")

    def test_the_pinned_python_of_the_wine_tests_stays(self):
        """The Wine tests of the launcher compare it with this Python. A script that fetches this Python can read the
        three lines with sed and grep, so they keep their form."""
        text = (windows.HERE / "windows.py").read_text(encoding="utf-8")
        for line in ('PYTHON = REPO / "port/build/win-python/python.zip"',
                     'PYTHON_SHA256 = "4acbed6dd1c744b0376e3b1cf57ce906f9dc9e95e68824584c8099a63025a3c3"',
                     "# https://www.python.org/ftp/python/3.12.10/python-3.12.10-embed-amd64.zip"):
            self.assertIn(f"\n{line}\n", text)

    def test_the_readme_and_notice_have_windows_line_ends(self):
        files = {name: source for name, source in windows.read_list().items() if name.endswith(("README.txt",
                                                                                               "NOTICE.txt"))}
        self.assertEqual(len(files), 2)
        windows.make(self.folder, files, "0", windows.romequal.release_settings())
        for name in files:
            data = (self.folder / name).read_bytes()
            with self.subTest(name):
                self.assertEqual(data.count(b"\n"), data.count(b"\r\n"))

    def test_the_readme_names_only_bat_files_of_the_package(self):
        text = (windows.HERE / "README.txt").read_text(encoding="utf-8")
        names = {Path(name).name for name in windows.read_list()}
        self.assertEqual([bat for bat in re.findall(r"[\w.-]+\.bat\b", text, re.I) if bat not in names], [])

    def test_no_bat_files_any_more(self):
        self.assertEqual([name for name in windows.read_list() if name.endswith(".bat")], [])
        self.assertEqual(list(windows.HERE.glob("*.bat")), [])

    def test_an_old_windows_stops(self):
        start.require_windows(18362)
        with self.assertRaisesRegex(ValueError, r"needs Windows 10 version 1903 or newer.*build 17763"):
            start.require_windows(17763)

    def test_the_rom_is_found_by_its_content(self):
        with tempfile.TemporaryDirectory() as folder, patch.object(start, "ROM_SIZE", 8), \
                patch.object(start, "US_SHA1", start.hashlib.sha1(b"the game").hexdigest()):
            folder = Path(folder)
            (folder / "a.z64").write_bytes(b"the gamE")
            (folder / "b.bin").write_bytes(b"the game, longer")
            self.assertIsNone(start.find_rom(folder))
            (folder / "my game é.Z64").write_bytes(b"the game")
            self.assertEqual(start.find_rom(folder).name, "my game é.Z64")

    def test_pacing(self):
        self.assertIsNone(start.pacing([(0, 1)]))
        exact = [(i / 30, 2 * i) for i in range(301)]  # each picture stays for two fields
        self.assertRegex(start.pacing(exact), r"600 fields in 10\.0 s = 60\.000 .*8 ms: 0, .*33 ms: 0\.")
        late = exact[:100] + [(t + .05, n) for t, n in exact[100:]]
        self.assertRegex(start.pacing(late), r"8 ms: 1, by more than 33 ms: 1\. Worst: 50\.0 ms")

    def test_play_shows_its_message_window(self):
        command = start.play_command(Path("rom.z64"), ["--trace"])
        self.assertEqual(command[-4:], ["--rom", "rom.z64", "--message-window", "--trace"])
        self.assertIn('p.add_argument("--message-window"', (PORT / "tools/play").read_text(encoding="utf-8"))

    def test_the_log_has_each_line_and_the_console_has_no_fields(self):
        code = "print('Software VI field=1 292x216', 'hello', 'field=7 task=2', sep='\\n'); raise SystemExit(3)"
        log, console = io.BytesIO(), io.BytesIO()
        handler = start.signal.getsignal(start.signal.SIGINT)
        self.addCleanup(start.signal.signal, start.signal.SIGINT, handler)
        self.assertEqual(start.play([sys.executable, "-c", code], log, console), 3)
        self.assertEqual(log.getvalue().count(b"field="), 2)
        self.assertIn(b"Exit status 3\n", log.getvalue())
        self.assertTrue(console.getvalue().startswith(b"hello\nPacing: 6 fields"))


# A stand-in for the presenter program: it keeps rom.path in a file and answers --choose-rom from a list.
FAKE_PRESENTER = """#!{python}
import os, sys
from pathlib import Path
saved, answers, calls = (Path(os.environ[name]) for name in ("LP_SAVED", "LP_ANSWERS", "LP_CALLS"))
with calls.open("a", encoding="utf-8") as file:
    file.write(" ".join(sys.argv[1:]) + "\\n")
if sys.argv[1:] == ["--settings"]:
    print("[video]\\nrenderer = rt64")
    if saved.exists():
        print("[rom]\\npath = " + saved.read_text(encoding="utf-8"))
elif sys.argv[1] == "--set":
    saved.write_text(sys.argv[2].removeprefix("rom.path="), encoding="utf-8")
elif sys.argv[1:] == ["--choose-rom"]:
    lines = answers.read_text(encoding="utf-8").splitlines() or ["2"]  # a presenter that fails
    answers.write_text("".join(line + "\\n" for line in lines[1:]), encoding="utf-8")
    status, _, path = lines[0].partition(" ")
    if path:
        print(path)
    sys.exit(int(status))
"""


class StartRom(unittest.TestCase):
    """How start.py finds the player's ROM in a package, on both systems: given, saved, beside the program, asked."""
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.work = Path(work.name)
        self.folder = self.work / "Spiele Ünï 日本"
        self.folder.mkdir()
        self.presenter = self.work / "presenter"
        self.presenter.write_text(FAKE_PRESENTER.format(python=sys.executable), encoding="utf-8")
        self.presenter.chmod(0o755)
        self.saved, self.answers, self.calls = (self.work / name for name in ("saved", "answers", "calls"))
        self.answers.write_text("")
        self.enterContext(patch.dict(start.os.environ, LP_SAVED=str(self.saved), LP_ANSWERS=str(self.answers),
                                     LP_CALLS=str(self.calls)))
        self.enterContext(patch.object(start, "ROM_SIZE", 8))
        self.enterContext(patch.object(start, "US_SHA1", start.hashlib.sha1(b"the game").hexdigest()))
        self.shown = []
        self.enterContext(patch.object(start, "show_message", self.shown.append))
        self.rom = self.rom_file(self.work / "my ROMs é/the game.z64")

    def rom_file(self, path, data=b"the game"):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path

    def choose(self, *options):
        return start.choose_rom(list(options), self.folder, self.presenter)

    def asked(self):
        return self.calls.read_text(encoding="utf-8").count("--choose-rom") if self.calls.exists() else 0

    def test_a_rom_beside_the_program_is_found_without_asking(self):
        self.rom_file(self.folder / "a wrong one.z64", b"the gamE")
        beside = self.rom_file(self.folder / "mine.n64")
        self.assertEqual(self.choose("--trace"), (beside, ["--trace"]))
        self.assertEqual(self.asked(), 0)
        self.assertFalse(self.saved.exists())  # it is found again next time

    def test_the_saved_rom_comes_before_the_search(self):
        self.saved.write_text(str(self.rom), encoding="utf-8")
        self.rom_file(self.folder / "mine.z64")
        self.assertEqual(self.choose(), (self.rom, []))
        self.assertEqual(self.asked(), 0)

    def test_the_dialog_asks_when_nothing_is_found_and_its_choice_is_kept(self):
        self.saved.write_text(str(self.work / "moved away.z64"), encoding="utf-8")
        self.answers.write_text(f"0 {self.rom}\n")
        self.assertEqual(self.choose(), (self.rom, []))
        self.assertEqual(self.saved.read_text(encoding="utf-8"), str(self.rom))
        self.assertEqual(self.choose(), (self.rom, []))
        self.assertEqual(self.asked(), 1)

    def test_a_wrong_file_from_the_dialog_asks_again(self):
        wrong = self.rom_file(self.work / "other game.z64", b"the gamE")
        self.answers.write_text(f"0 {wrong}\n0 {self.rom}\n")
        self.assertEqual(self.choose(), (self.rom, []))
        self.assertEqual(self.asked(), 2)
        self.assertEqual(len(self.shown), 1)
        self.assertRegex(self.shown[0], r"(?s)is not the ROM of the US version.*other game\.z64")

    def test_a_cancel_gives_the_reason_and_keeps_nothing(self):
        self.answers.write_text("1\n")
        with self.assertRaisesRegex(ValueError, "(?s)needs your own ROM of the US version.*Spiele Ünï 日本"):
            self.choose()
        self.assertEqual((self.asked(), self.shown), (1, []))
        self.assertFalse(self.saved.exists())

    def test_without_a_dialog_the_player_reads_the_reason_in_a_window(self):
        self.enterContext(patch.dict(start.os.environ, DISPLAY=":0"))
        for answers in "3\n", "":  # the presenter has no dialog, or the presenter fails
            with self.subTest(answers=answers):
                self.answers.write_text(answers)
                self.shown.clear()
                with self.assertRaisesRegex(ValueError, "needs your own ROM") as error:
                    self.choose()
                self.assertEqual(self.shown, [str(error.exception)])
        self.presenter.unlink()
        with self.assertRaisesRegex(ValueError, "needs your own ROM"):
            self.choose()

    def test_without_a_display_the_reason_goes_to_the_console_only(self):
        # On Linux with neither DISPLAY nor WAYLAND_DISPLAY, a message window could still find a desktop (SDL tries
        # zenity). The reason goes to the console and the log.
        self.answers.write_text("3\n")
        self.enterContext(patch.object(start, "WINDOWS", False))
        environ = {key: value for key, value in start.os.environ.items() if key not in ("DISPLAY", "WAYLAND_DISPLAY")}
        self.enterContext(patch.dict(start.os.environ, environ, clear=True))
        with self.assertRaisesRegex(ValueError, "needs your own ROM"):
            self.choose()
        self.assertEqual((self.asked(), self.shown), (1, []))

    def test_automatic_runs_never_ask(self):
        for options in (["--frames", "60"], ["--fast"], ["--replay-last"], ["--virtual", "chapter"], ["-h"], ["--help"],
                        ["--stop-after-pads=5"], ["--controllers"], ["--recover", "x", "--out", "y"]):
            with self.subTest(options=options), self.assertRaisesRegex(ValueError, "needs your own ROM"):
                self.choose(*options)
        self.assertEqual((self.asked(), self.shown), (0, []))

    def test_a_given_rom_is_used_and_kept_after_the_check(self):
        self.rom_file(self.folder / "mine.z64")
        for options in ([str(self.rom), "--trace"], ["--trace", "--rom", str(self.rom)],
                        ["--trace", f"--rom={self.rom}"]):
            with self.subTest(options=options):
                self.saved.unlink(missing_ok=True)
                self.assertEqual(self.choose(*options), (self.rom, ["--trace"]))
                self.assertEqual(self.saved.read_text(encoding="utf-8"), str(self.rom))
        self.assertEqual(self.asked(), 0)

    def test_a_rom_dropped_on_a_shortcut_with_options_is_the_last_word(self):
        self.rom_file(self.folder / "mine.z64")
        rom = self.work / "Dropped.Z64"
        self.rom_file(rom)
        self.assertEqual(self.choose("--renderer", "software", str(rom)), (rom, ["--renderer", "software"]))
        self.assertEqual(self.saved.read_text(encoding="utf-8"), str(rom))
        # Not the value of an option of a file, and not a word without the extension of a ROM.
        for options in (["--save", str(rom)], ["--trace", str(self.work / "notes.txt")]):
            with self.subTest(options=options):
                self.saved.unlink(missing_ok=True)
                self.assertEqual(self.choose(*options)[1], options)
                self.assertFalse(self.saved.exists())
        with self.assertRaisesRegex(ValueError, "Give only one ROM"):
            self.choose("--rom", str(rom), "--trace", str(rom))

    def test_a_given_wrong_file_goes_to_play_unsaved(self):
        # play checks the ROM and gives its own reason.
        wrong = self.rom_file(self.work / "other game.z64", b"the gamE")
        for given in wrong, self.work / "missing.z64":
            with self.subTest(given=given):
                self.assertEqual(self.choose(str(given)), (given, []))
        self.assertFalse(self.saved.exists())

    @unittest.skipUnless(sys.platform == "linux", "a file name of bytes that are not UTF-8")
    def test_a_rom_name_that_is_not_utf8_plays_but_is_not_kept(self):
        rom = Path(start.os.fsdecode(bytes(self.work) + b"/Nintendo_\xff.z64"))
        self.rom_file(rom)
        with patch("sys.stderr", io.StringIO()) as report:
            self.assertEqual(self.choose(str(rom)), (rom, []))
        self.assertFalse(self.saved.exists())
        self.assertIn("not UTF-8", report.getvalue())
        self.answers.write_text(f"0 {self.work / 'not used'}\n")  # the dialog is not needed: the ROM is not kept
        self.assertEqual(self.choose(str(rom)), (rom, []))

    def test_a_saved_rom_that_is_good_is_found_without_a_search(self):
        self.saved.write_text(str(self.rom), encoding="utf-8")
        hashed = []
        real = start.is_us_rom
        with patch.object(start, "is_us_rom", lambda path: hashed.append(path) or real(path)):
            self.rom_file(self.folder / "mine.z64")
            self.assertEqual(self.choose(), (self.rom, []))
        self.assertEqual(hashed, [self.rom])

    def test_one_rom_only(self):
        for options in ([str(self.rom), "--rom", str(self.rom)], [str(self.rom), f"--rom={self.rom}"],
                        ["--rom", str(self.rom), f"--rom={self.rom}"]):
            with self.subTest(options=options), self.assertRaisesRegex(ValueError, "Give only one ROM"):
                self.choose(*options)
        self.assertFalse(self.saved.exists())

    def test_a_relative_rom_is_kept_as_an_absolute_path(self):
        cwd = Path.cwd()
        start.os.chdir(self.rom.parent)
        self.addCleanup(start.os.chdir, cwd)
        self.assertEqual(self.choose("the game.z64")[0], Path("the game.z64"))
        self.assertEqual(self.saved.read_text(encoding="utf-8"), str(self.rom))


class StartLog(unittest.TestCase):
    def test_linux_writes_a_log_in_the_state_folder(self):
        with tempfile.TemporaryDirectory() as work, patch.object(start, "WINDOWS", False), \
                patch.dict(start.os.environ, XDG_STATE_HOME=str(Path(work, "state"))), \
                patch.object(start, "choose_rom", lambda options, *_: (Path("rom.z64"), options)), \
                patch.object(start, "play_command", lambda rom, options: [
                    sys.executable, "-c", f"print('hello', {str(rom)!r}, {options!r})"]), \
                patch.object(start, "require_windows", side_effect=AssertionError("Windows only")), \
                patch("sys.stdout", io.TextIOWrapper(io.BytesIO())) as console:
            handler = start.signal.getsignal(start.signal.SIGINT)
            self.addCleanup(start.signal.signal, start.signal.SIGINT, handler)
            self.assertEqual(start.main(["--trace"]), 0)
            log, = Path(work, "state/sloprano64/logs").iterdir()
            text = log.read_text(encoding="utf-8")
            self.assertIn("hello rom.z64 ['--trace']", text)
            self.assertIn("ROM: rom.z64", text)
            self.assertTrue(text.endswith("Exit status 0\n"))
            console.flush()
            self.assertIn(f"Log: {log}", console.buffer.getvalue().decode())

    @unittest.skipUnless(sys.platform == "linux", "a file name of bytes that are not UTF-8")
    def test_the_log_keeps_a_rom_name_that_is_not_utf8(self):
        rom = Path(start.os.fsdecode(b"/roms/Nintendo_\xff.z64"))
        with tempfile.TemporaryDirectory() as work, patch.object(start, "WINDOWS", False), \
                patch.dict(start.os.environ, XDG_STATE_HOME=work), \
                patch.object(start, "choose_rom", lambda options, *_: (rom, options)), \
                patch.object(start, "play_command", lambda rom, options: [sys.executable, "-c", "pass"]), \
                patch("sys.stdout", io.TextIOWrapper(io.BytesIO())):
            handler = start.signal.getsignal(start.signal.SIGINT)
            self.addCleanup(start.signal.signal, start.signal.SIGINT, handler)
            self.assertEqual(start.main([]), 0)
            log, = Path(work, "sloprano64/logs").iterdir()
            self.assertIn(b"ROM: /roms/Nintendo_\xff.z64\n", log.read_bytes())

    def test_a_missing_rom_is_in_the_log(self):
        def no_rom(*_):
            raise ValueError("needs your own ROM")
        with tempfile.TemporaryDirectory() as work, patch.object(start, "WINDOWS", False), \
                patch.dict(start.os.environ, XDG_STATE_HOME=work), patch.object(start, "choose_rom", no_rom), \
                patch("sys.stdout", io.TextIOWrapper(io.BytesIO())):
            with self.assertRaisesRegex(ValueError, "needs your own ROM"):
                start.main([])
            log, = Path(work, "sloprano64/logs").iterdir()
            self.assertTrue(log.read_text(encoding="utf-8").endswith("needs your own ROM\nExit status 1\n"))

    def test_the_package_root_is_given_by_the_start_program(self):
        with patch.dict(start.os.environ, SLOPRANO64_FOLDER="/home/ann/Games"):
            self.assertEqual(start.package_root(), Path("/home/ann/Games"))
        with patch.dict(start.os.environ, SLOPRANO64_FOLDER=""):
            self.assertEqual(start.package_root(), start.HERE.parent)


if __name__ == "__main__":
    unittest.main()
