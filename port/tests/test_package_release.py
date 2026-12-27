"""The game programs of the packages are release programs (ADR 0025): port/package/romrelease.py,
windows.py and the ROM table tool's statuses. The builds, the tool's search and Wine are stand-ins; no ROM."""
import contextlib
import hashlib
import inspect
import io
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import types
import unittest
from unittest.mock import patch
import zlib

PORT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(PORT / "package"), str(PORT / "tools")]
import romequal  # noqa: E402
import romrelease  # noqa: E402
import romtables  # noqa: E402
import windows  # noqa: E402

RUN = b"a run of the game's tables, set to zero by the tool"  # made up, not game bytes
SETTINGS = {"version": "1.0.0", "holder": "the Sloprano 64 authors", "release": False}
COMMIT = "0123abcde"


def program(kind="built", body=RUN, head=b"MZ"):
    """The bytes of a made-up game program with a map of the ROM tables, as the build (built), the tool with --check
    (check) or the tool (release) leaves it. head: its first two bytes (a PE program starts with MZ)."""
    flags = {"built": 0, "check": romtables.FILLED, "release": romtables.FILLED | romtables.ZEROED}[kind]
    count = 0 if kind == "built" else 1
    header = romtables.HEADER.pack(romtables.MAGIC, romtables.VERSION, 4, count, flags, 0, 0x80800000)
    return head + bytes(62) + header + bytes(64) + (bytes(len(body)) if kind == "release" else body)


class FakeTool:
    """romrelease.run in place of the tool and its search: the tool writes OUT as the kind given, or stops with a
    status; the search exits with its status. calls: the commands, in order."""

    def __init__(self, tool=0, search=0, kind="release"):
        self.tool, self.search, self.kind, self.calls = tool, search, kind, []

    def __call__(self, command):
        command = [str(word) for word in command]
        self.calls.append(command)
        if "--search" in command:
            text = "romtables: 0x80901000+40 in .rdata (gTable) equals ROM\n" if self.search == 1 else ""
            return self.search, text + f"romtables: {command[7]}: {int(self.search == 1)} runs outside", 0.0
        if self.tool:
            return self.tool, "romtables: the run at file offset 0x400 does not equal its source game_data", 0.0
        out = Path(command[command.index("--out") + 1])
        out.write_bytes(program(self.kind))
        return 0, "romtables: 1 runs, 51 bytes, set to zero", 0.0


class Repository(unittest.TestCase):
    """A made-up repository with the two built game programs of windows.RELEASE and their maps."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.repo = Path(folder.name)
        for name in windows.RELEASE:
            built, mapfile, _ = windows.release_paths(name)
            (self.repo / built).parent.mkdir(parents=True, exist_ok=True)
            (self.repo / built).write_bytes(program("built"))
            (self.repo / mapfile).write_text("a map\n")
        # The Linux conker of GAME and its GNU ld map (made up), with the stamp of COMMIT.
        self.game = (self.repo / windows.GAME[0] / "conker", self.repo / windows.GAME[0] / "conker.map")
        self.game[0].parent.mkdir(parents=True)
        self.game[0].write_bytes(b"\x7fELF the Linux conker")
        self.game[1].write_text("a GNU ld map\n")
        windows.game_pair(COMMIT, self.repo, write=True)
        self.files = {**{name: windows.release_paths(name)[2] for name in windows.RELEASE},
                      "program/version.txt": "version:"}
        self.out = self.repo / "port/build/package"
        self.out.mkdir(parents=True)

    def version_file(self, commit=COMMIT, release=False):
        """program/version.txt of a package folder, as windows.make writes it."""
        path = self.out / windows.NAME / "program/version.txt"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(windows.version_text({**SETTINGS, "release": release}, commit))

    def args(self):
        return types.SimpleNamespace(rom=self.repo / "rom.z64", extracted=self.repo / "assets", out=self.out)

    @contextlib.contextmanager
    def package(self, tool, *words, settings=SETTINGS, commit=COMMIT):
        """windows.main() on the made-up repository: the builds, the licenses, the paths, the game data search
        of the other files and the single .exe are stand-ins. Yields the stand-in of single_exe.build."""
        argv = ["windows.py", "--rom", str(self.repo / "rom.z64"), "--extracted", str(self.repo / "assets"),
                "--out", str(self.out), *map(str, words)]
        stand_ins = [patch.object(windows, "REPO", self.repo),
                     patch.object(windows, "read_list", return_value=self.files),
                     patch.object(romequal, "release_settings", return_value=settings),
                     patch.object(romrelease, "need_sources"), patch.object(romrelease, "loads", return_value=1),
                     patch.object(romrelease, "only_tables"),
                     patch.object(windows, "build_release"), patch.object(windows, "check_fresh"),
                     patch.object(windows, "check_play"),
                     patch.object(windows, "version", return_value=commit), patch.object(romrelease, "run", tool),
                     patch.object(windows, "check_names"), patch.object(windows, "check_icon"),
                     patch.object(windows, "check_link_time"),
                     patch.object(windows, "check_licenses"), patch.object(windows, "check_sun"),
                     patch.object(windows, "machine_patterns_here", return_value=[]),
                     patch.object(windows, "holder_patterns", return_value=[]), patch.object(romequal, "release_index"),
                     patch.object(windows, "check_game_data"), patch.object(windows, "check_exe"),
                     patch("sys.argv", argv), patch("sys.stdout", io.StringIO())]
        with contextlib.ExitStack() as stack:
            for stand_in in stand_ins:
                stack.enter_context(stand_in)
            yield stack.enter_context(patch.object(windows.single_exe, "build",
                                                   side_effect=lambda *a, **_: Path(a[2]).write_bytes(b"MZ")))


class Refusals(Repository):
    def test_a_tool_stop_stops_the_package(self):
        """The tool stops (status 2): no release program, no package folder, no .exe."""
        tool = FakeTool(tool=2)
        with self.package(tool) as build, self.assertRaisesRegex(windows.Stop, r"conker.exe: the ROM table tool "
                                                                               r"stopped \(status 2\), so it is not "
                                                                               r"packaged:\n  romtables: the run at"):
            windows.main()
        build.assert_not_called()
        self.assertFalse((self.out / windows.NAME).exists())
        self.assertEqual(sorted(p.name for p in self.repo.rglob("*-release.exe")), [])
        self.assertEqual(sorted(p.name for p in self.repo.rglob("*-release.exe.part")), [])
        self.assertNotIn("--check", tool.calls[0])

    def refused(self):
        """No program stands at a release path or in a package folder, and no staged file stays."""
        self.assertFalse((self.out / windows.NAME).exists())
        self.assertEqual(sorted(p.name for p in self.repo.rglob("*") if p.name.endswith(("-release.exe", ".part"))),
                         [])

    def test_a_stop_on_one_program_deletes_the_release_program_of_an_earlier_run(self):
        """The tool stops on conker.exe. conker-play-release.exe of an earlier run must not stay at its
        release path, as package/release/build.sh removes both programs."""
        for name in windows.RELEASE:
            (self.repo / windows.release_paths(name)[2]).write_bytes(program("release"))
        with self.package(FakeTool(tool=2)) as build, self.assertRaisesRegex(windows.Stop, "conker.exe: the ROM table "
                                                                                          "tool stopped"):
            windows.main()
        build.assert_not_called()
        self.refused()

    def test_a_release_path_that_is_the_rom_is_not_deleted(self):
        """Distinct refused inside the try, and the cleanup then deleted the release paths, also the
        file given as --rom. Both programs' paths are checked before anything is deleted."""
        rom = self.repo / windows.release_paths("program/conker-play.exe")[2]
        rom.write_bytes(b"THE ROM")
        args = types.SimpleNamespace(rom=rom, extracted=self.repo / "assets", out=self.out)
        with patch.object(romrelease, "run", FakeTool()), patch.object(romrelease, "loads", return_value=1), \
                patch.object(romrelease, "search", return_value=0), patch("sys.stdout", io.StringIO()), \
                self.assertRaisesRegex(windows.Stop, "is the ROM: the release program must be another file"):
            windows.make_release(self.files, args, self.repo, COMMIT)
        self.assertEqual(rom.read_bytes(), b"THE ROM")
        self.assertFalse((self.repo / windows.release_paths("program/conker.exe")[2]).exists())

    def test_a_found_run_stops_the_package(self):
        """The release search of romtables.py finds a run outside the allow list (status 1): no .exe, and the refused
        program never stands at its release path or in the package folder."""
        tool = FakeTool(search=1)
        release = self.repo / windows.release_paths("program/conker.exe")[2]
        with self.package(tool) as build, self.assertRaisesRegex(
                windows.Stop, r"conker-release.exe.part: the release search found runs of 31 bytes or more outside "
                              r"the allow list, or strings that the string pass would take, so it is not packaged:\n  "
                              r"romtables: 0x80901000\+40 in .rdata \(gTable\)"):
            windows.main()
        build.assert_not_called()
        self.refused()
        searches = [c for c in tool.calls if "--search" in c]
        self.assertEqual(len(searches), 1)
        # The search reads the staged file, with the map of its build.
        self.assertEqual(searches[0][7], str(release) + ".part")
        self.assertEqual(searches[0][-1], str(self.repo / windows.release_paths("program/conker.exe")[1]))

    def test_a_search_that_stops_stops_the_package(self):
        tool = FakeTool(search=2)
        with self.package(tool) as build, self.assertRaisesRegex(windows.Stop, r"the release search stopped "
                                                                               r"\(status 2\)"):
            windows.main()
        build.assert_not_called()
        self.refused()

    def test_a_program_that_does_not_load_stops_the_package(self):
        """romrelease.loads refuses the tool's output: no release program, no folder, no search."""
        tool = FakeTool()
        with self.package(tool) as build, \
                patch.object(romrelease, "loads", side_effect=romequal.Stop("run 3 of its map is not zero")), \
                self.assertRaisesRegex(windows.Stop, r"conker-release.exe.part does not load as a release program: "
                                                     r"run 3 of its map is not zero"):
            windows.main()
        build.assert_not_called()
        self.refused()
        self.assertFalse([c for c in tool.calls if "--search" in c])

    def test_the_package_needs_the_rom_and_the_extract(self):
        """Without the ROM or the extract windows.py stops first, with a message that names the missing part."""
        rom = self.repo / "rom.z64"
        argv = ["windows.py", "--rom", str(rom), "--extracted", str(self.repo / "assets")]
        with patch("sys.argv", argv), patch.object(windows, "build_release") as build:
            with self.assertRaisesRegex(windows.Stop, r"the release programs need the US ROM and the extract of "
                                                      r"`make extract` \(ADR 0025\): there is no ROM at .*rom.z64. "
                                                      r"Give it with --rom"):
                windows.main()
            rom.write_bytes(b"\x80\x37\x12\x40" + bytes(60))
            with self.assertRaisesRegex(windows.Stop, r"rom.z64 is not the US ROM"):
                windows.main()
            with patch.object(romequal.gamedatacheck, "rom_bytes", return_value=b"us"), \
                    patch.object(romequal, "US_SHA1", hashlib.sha1(b"us").hexdigest()):
                with self.assertRaisesRegex(windows.Stop, r"assets does not hold the extract \(game/rzip and rzip\). "
                                                          r"Run `make extract`"):
                    windows.main()
                for part in "game/rzip/code", "rzip/assets00":
                    (self.repo / "assets" / part).mkdir(parents=True)
                    (self.repo / "assets" / part / "0000.bin").write_bytes(b"")
                with patch.object(romrelease, "EXTRACT", romrelease.extract_digest(self.repo / "assets")):
                    romrelease.need_sources(rom, self.repo / "assets")
        build.assert_not_called()

    def test_an_incomplete_extract_stops(self):
        """The tool and the search read one index, so a file missing from the extract hides its runs from
        both: the extract must be the whole extract of the US ROM, file by file."""
        rom, extracted = self.repo / "rom.z64", self.repo / "assets"
        rom.write_bytes(b"us")
        for name in "game/rzip/code/0000.bin", "game/rzip/code/0005.bin", "rzip/assets00/0000.bin":
            (extracted / name).parent.mkdir(parents=True, exist_ok=True)
            (extracted / name).write_bytes(name.encode())
        whole = romrelease.extract_digest(extracted)
        with patch.object(romequal.gamedatacheck, "rom_bytes", return_value=b"us"), \
                patch.object(romequal, "US_SHA1", hashlib.sha1(b"us").hexdigest()), \
                patch.object(romrelease, "EXTRACT", whole, create=True):
            romrelease.need_sources(rom, extracted)
            (extracted / "game/rzip/code/0005.bin").unlink()
            with self.assertRaisesRegex(romequal.Stop, r"assets is not the whole extract of the US ROM. Its game/rzip "
                                                       r"and rzip hold 2 files .*, the extract holds 3 .* A file is "
                                                       r"missing or changed"):
                romrelease.need_sources(rom, extracted)
            (extracted / "game/rzip/code/0005.bin").write_bytes(b"changed")
            with self.assertRaisesRegex(romequal.Stop, r"hold 3 files .* A file is missing or changed"):
                romrelease.need_sources(rom, extracted)

    @unittest.skipUnless((PORT.parent / "assets/game/rzip").is_dir(), "needs the extract of `make extract` (assets/)")
    def test_the_digest_is_the_extract_of_the_us_rom(self):
        self.assertEqual(romrelease.extract_digest(PORT.parent / "assets"), romrelease.EXTRACT)


class Shipped(Repository):
    def test_the_list_names_the_release_programs(self):
        """windows-files.tsv names the output of the tool for both game programs, never the program of the build."""
        files = windows.read_list()
        for name in "program/conker.exe", "program/conker-play.exe":
            built, _, release = windows.release_paths(name)
            self.assertEqual(files[name], release)
            self.assertTrue(release.endswith("-release.exe"))
            self.assertNotIn(built, files.values())
        self.assertEqual(sorted(windows.RELEASE), ["program/conker-play.exe", "program/conker.exe"])

    def test_the_package_ships_the_release_programs(self):
        """A whole run: the tool writes the release programs, and the folder and the .exe hold their bytes."""
        tool = FakeTool()
        with self.package(tool) as build:
            windows.main()
        build.assert_called_once()
        shipped = dict(build.call_args.args[0])
        for name in windows.RELEASE:
            built, _, release = windows.release_paths(name)
            data = (self.out / windows.NAME / name).read_bytes()
            self.assertEqual(data, (self.repo / release).read_bytes())
            self.assertEqual(data, program("release"))
            self.assertNotEqual(data, (self.repo / built).read_bytes())
            self.assertEqual(shipped[name[len("program/"):]], data)
        tools = [c for c in tool.calls if "--search" not in c]
        self.assertEqual([c[7] for c in tools], [str(self.repo / windows.release_paths(n)[0]) for n in windows.RELEASE])
        self.assertTrue(all("--check" not in c and "--map" in c for c in tools))
        # The tool and the search get the Linux conker of GAME and its map, of the stamp of this run.
        pair = ["--game-elf", str(self.game[0]), "--game-map", str(self.game[1])]
        self.assertTrue(all(c[c.index("--game-elf"):c.index("--game-elf") + 4] == pair for c in tool.calls))
        self.assertIn(f"commit {COMMIT}\n", (self.repo / windows.GAME[0] / "package-stamp.txt").read_text())
        # One search of each program, on the staged file before it gets its name. The check of the folder reads the
        # same bytes (their SHA-256), so it does not search again.
        searches = [c[7] for c in tool.calls if "--search" in c]
        self.assertEqual(searches, [str(self.repo / windows.release_paths(n)[2]) + ".part" for n in windows.RELEASE])

    def test_a_built_or_check_program_does_not_ship(self):
        """The package check reads the map: only the tool's output without --check is a release program. This holds
        in windows.py --check too."""
        folder = self.out / windows.NAME / "program"
        self.version_file()
        for name in windows.RELEASE:
            (self.repo / windows.release_paths(name)[2]).write_bytes(program("release"))
        windows.game_pair(COMMIT, self.repo, write=True, release=True)
        for kind in "built", "check", "release":
            for name in windows.RELEASE:
                (self.out / windows.NAME / name).write_bytes(program(kind))
            with self.subTest(kind), patch.object(romrelease, "run", FakeTool()), \
                    patch.object(romrelease, "loads", return_value=1), patch.object(romrelease, "only_tables"), \
                    patch("sys.stdout", io.StringIO()), patch.object(windows, "REPO", self.repo):
                if kind == "release":
                    windows.check_release(self.out / windows.NAME, self.files, self.args())
                else:
                    with self.assertRaisesRegex(windows.Stop, rf"program/conker.exe is the {kind} program, not the "
                                                              r"release program"):
                        windows.check_release(self.out / windows.NAME, self.files, self.args())
        (folder / "conker.exe").write_bytes(b"MZ" + bytes(200))
        with self.assertRaisesRegex(windows.Stop, "program/conker.exe: it has no map of the ROM tables"), \
                patch.object(windows, "REPO", self.repo):
            windows.check_release(self.out / windows.NAME, self.files, self.args())

    def test_the_release_trees_have_the_options_of_the_gated_trees(self):
        """build_release configures each tree with the options of its gated tree and PORT_ROM_TABLES=ON."""
        calls = []

        def run(command, **_):
            calls.append([str(w) for w in command])
            return subprocess.CompletedProcess(command, 0, "")
        with patch.object(windows.subprocess, "run", run), patch("sys.stdout", io.StringIO()):
            windows.build_release(self.repo)
        options = {c[8]: [w for w in c if w.startswith("-D")] for c in calls if "cmake" in c[5]}
        port = self.repo / "port"
        gated = ["-DCMAKE_TOOLCHAIN_FILE=" + str(port / "toolchain/windows/x86_64-w64-mingw32.cmake"),
                 "-DCMAKE_BUILD_TYPE=Release", "-DPORT_64BIT=ON"]
        self.assertEqual(options[str(self.repo / "port/build/win-clang-release-64-rt")],
                         gated + ["-DPORT_ROM_TABLES=ON"])
        self.assertEqual(options[str(self.repo / "port/build/rt64/game-windows-rt")],
                         gated + ["-DPORT_RT64_INPROC=ON", "-DPORT_ROM_TABLES=ON"])
        # The same options as the README's strict tree and build-windows.sh's game tree.
        readme = (PORT / "README.md").read_text()
        self.assertIn("-DCMAKE_TOOLCHAIN_FILE=$PWD/port/toolchain/windows/x86_64-w64-mingw32.cmake "
                      "-DCMAKE_BUILD_TYPE=Release -DPORT_64BIT=ON", readme.replace("\\\n  ", ""))
        rt64 = (PORT / "rt64/build-windows.sh").read_text()
        self.assertIn('-DCMAKE_TOOLCHAIN_FILE="$PWD/toolchain/windows/x86_64-w64-mingw32.cmake" '
                      '-DCMAKE_BUILD_TYPE=Release)', rt64)
        self.assertIn('cmake -S . -B "$game" "${args[@]}" -DPORT_64BIT=ON -DPORT_RT64_INPROC=ON\n', rt64)
        self.assertTrue(any("gpulayoutcheck.py" in w for c in calls for w in c))
        # The Linux conker of the variable pass, built in this run in the Linux toolchain, with the options
        # of the strict tree of package/release/build.sh.
        linux = [c for c in calls if c[0] == str(port / "toolchain/run.sh")]
        self.assertEqual([(c[8], c[9]) for c in linux], [(str(self.repo / windows.GAME[0]), "conker")])
        self.assertEqual(options[str(self.repo / windows.GAME[0])], [w for w in windows.GAME[1] if w.startswith("-D")])
        strict = (PORT / "package/release/build.sh").read_text()
        self.assertIn('cmake -S "$port" -B "$out/strict" -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Release '
                      '-DPORT_64BIT=ON \\\n        -DPORT_ROM_TABLES=ON\n', strict)
        self.assertEqual(set(windows.GAME[1]), {"-G", "Ninja", "-DCMAKE_C_COMPILER=clang", "-DCMAKE_BUILD_TYPE=Release",
                                                "-DPORT_64BIT=ON", "-DPORT_ROM_TABLES=ON"})


class SameCommit(Repository):
    """The Linux conker that gives the variables of the Windows programs must
    be of the package's commit. windows.py builds it in the same run and stamps it; it refuses another."""

    def test_the_stamp_names_the_commit_and_the_files(self):
        self.assertEqual(windows.game_pair(COMMIT, self.repo), self.game)
        stamp = (self.repo / windows.GAME[0] / "package-stamp.txt").read_text().splitlines()
        self.assertEqual(stamp[0], f"commit {COMMIT}")
        self.assertEqual([line.split(" ", 1)[1] for line in stamp[1:]],
                         [str(p) for p in (*self.game, *(self.repo / path for n in windows.RELEASE
                                                         for path in windows.release_paths(n)[:2]))])

    def test_another_commit_is_refused(self):
        with self.assertRaisesRegex(windows.Stop, r"the Linux conker of the variable pass is of commit 0123abcde, and "
                                                  r"the package of commit 4567"):
            windows.game_pair("4567abcde", self.repo)

    def test_a_conker_built_again_is_refused(self):
        """A build after the stamp (another tree state) changes the conker, its map or a built program."""
        for path in (*self.game, self.repo / windows.release_paths("program/conker.exe")[0]):
            old = path.read_bytes()
            path.write_bytes(old + b" built again")
            with self.subTest(path.name), self.assertRaisesRegex(windows.Stop, rf"changed after the build of commit "
                                                                               rf"{COMMIT}: {path}\. Make"):
                windows.game_pair(COMMIT, self.repo)
            path.write_bytes(old)
        self.game[0].unlink()
        with self.assertRaisesRegex(windows.Stop, "conker is missing"):
            windows.game_pair(COMMIT, self.repo)

    def test_no_stamp_is_refused(self):
        (self.repo / windows.GAME[0] / "package-stamp.txt").unlink()
        with self.assertRaisesRegex(windows.Stop, "package-stamp.txt is missing: the Linux conker has no record of its "
                                                  "commit"), \
                patch.object(romrelease, "run") as tool:
            windows.make_release(self.files, self.args(), self.repo, COMMIT)
        tool.assert_not_called()

    def test_the_check_of_a_package_of_another_commit_is_refused(self):
        """windows.py --check builds nothing: it takes the pair only if the stamp names the commit of version.txt."""
        self.stamp_release()
        self.shipped()
        self.version_file("89abcdef0")
        tool = FakeTool()
        with patch.object(romrelease, "run", tool), patch.object(romrelease, "loads", return_value=1), \
                patch("sys.stdout", io.StringIO()), patch.object(romrelease, "only_tables"), \
                self.assertRaisesRegex(windows.Stop, "the package of commit 89abcdef0"):
            windows.check_release(self.out / windows.NAME, self.files, self.args(), self.repo)
        self.assertEqual(tool.calls, [])
        self.version_file()
        with patch.object(romrelease, "run", tool), patch.object(romrelease, "loads", return_value=1), \
                patch("sys.stdout", io.StringIO()), patch.object(romrelease, "only_tables"):
            windows.check_release(self.out / windows.NAME, self.files, self.args(), self.repo)
        self.assertEqual(len(tool.calls), 2)
        self.assertTrue(all(c[c.index("--game-elf") + 1] == str(self.game[0]) for c in tool.calls))

    def stamp_release(self, tag=b""):
        """The release programs of a windows.py run (made up), and the stamp that main writes after make_release."""
        for name in windows.RELEASE:
            (self.repo / windows.release_paths(name)[2]).write_bytes(program("release") + tag)
        windows.game_pair(COMMIT, self.repo, write=True, release=True)

    def shipped(self, tag=b""):
        """A package folder of COMMIT with the release programs of stamp_release(tag)."""
        self.version_file()
        for name in windows.RELEASE:
            (self.out / windows.NAME / name).write_bytes(program("release") + tag)

    def test_the_stamp_covers_the_lld_maps(self):
        """--check reads the lld map of each Windows program, so the stamp names them too."""
        for name in windows.RELEASE:
            mapfile = self.repo / windows.release_paths(name)[1]
            old = mapfile.read_text()
            mapfile.write_text("the lld map of another link\n")
            with self.subTest(name), self.assertRaisesRegex(windows.Stop, rf"changed after the build of commit "
                                                                          rf"{COMMIT}: {mapfile}\. Make"):
                windows.game_pair(COMMIT, self.repo)
            mapfile.write_text(old)
        windows.game_pair(COMMIT, self.repo)

    def test_the_check_ties_the_package_to_its_exact_builds(self):
        """Version() gives COMMIT-changed for any dirty tree, so two dirty states share one label. The
        stamp also names the release programs of the run, and --check takes a package only if each shipped program is
        that release program and equals its stamped built program outside the map (only_tables)."""
        self.stamp_release()
        self.shipped()
        tool = FakeTool()
        with patch.object(romrelease, "run", tool), patch.object(romrelease, "loads", return_value=1), \
                patch.object(romrelease, "only_tables") as only, patch("sys.stdout", io.StringIO()):
            windows.check_release(self.out / windows.NAME, self.files, self.args(), self.repo)
        self.assertEqual([c.args for c in only.call_args_list],
                         [((self.repo / windows.release_paths(n)[0]).read_bytes(), program("release"), self.args().rom)
                          for n in windows.RELEASE])
        self.assertEqual(len(tool.calls), 2)
        # windows.py ran again on another dirty state with the same label: its stamp names other release programs.
        self.stamp_release(b" of dirty state B")
        with patch.object(romrelease, "run", FakeTool()) as tool, patch.object(romrelease, "loads", return_value=1), \
                patch.object(romrelease, "only_tables"), patch("sys.stdout", io.StringIO()), \
                self.assertRaisesRegex(windows.Stop, r"program/conker.exe is not the release program "
                                                     r".*conker-release.exe of the stamped build"):
            windows.check_release(self.out / windows.NAME, self.files, self.args(), self.repo)
        self.assertEqual(tool.calls, [])
        # A stamp without the release programs (written before make_release) does not serve --check.
        windows.game_pair(COMMIT, self.repo, write=True)
        with patch.object(romrelease, "loads", return_value=1), \
                self.assertRaisesRegex(windows.Stop, r"package-stamp.txt: these files changed after the build"):
            windows.check_release(self.out / windows.NAME, self.files, self.args(), self.repo)
        # A shipped program that differs from its built program outside the map is refused.
        self.stamp_release()
        with patch.object(romrelease, "run", FakeTool()), patch.object(romrelease, "loads", return_value=1), \
                patch.object(romrelease, "only_tables", side_effect=romequal.Stop("it differs at 0x40")), \
                patch("sys.stdout", io.StringIO()), \
                self.assertRaisesRegex(windows.Stop, r"program/conker.exe: it differs at 0x40"):
            windows.check_release(self.out / windows.NAME, self.files, self.args(), self.repo)

    def test_the_commit_of_version_txt(self):
        for release, commit in (False, "0123abcde-changed"), (True, None):
            text = windows.version_text({**SETTINGS, "release": release}, "0123abcde-changed")
            self.assertEqual(windows.package_commit(text), commit)
            self.assertEqual(windows.package_commit(text.replace("\n", "\r\n")), commit)
        for text in ("Sloprano 64\n", "Sloprano 64 1.0.0 for Windows (0123abcde)\n", "Sloprano 64 1.0.0 for Windows, test package\n",
                     "Sloprano 64 1.0.0 for Linux\n", ""):
            with self.subTest(text), self.assertRaisesRegex(windows.Stop, "not a text that windows.py writes"):
                windows.package_commit(text)

    def test_the_check_of_a_release_takes_the_commit_of_the_checkout(self):
        """version.txt of a release names no commit. The stamp must then be of the checkout, or of the run (commit)."""
        self.stamp_release()
        self.shipped()
        self.version_file(release=True)
        self.assertNotIn(COMMIT, (self.out / windows.NAME / "program/version.txt").read_text())

        def check(checkout, commit=None):
            tool = FakeTool()
            with patch.object(romrelease, "run", tool), patch.object(romrelease, "loads", return_value=1), \
                    patch("sys.stdout", io.StringIO()), patch.object(romrelease, "only_tables"), \
                    patch.object(windows, "version", return_value=checkout):
                windows.check_release(self.out / windows.NAME, self.files, self.args(), self.repo, commit=commit)
            return tool
        self.assertEqual(len(check(COMMIT).calls), 2)
        self.assertEqual(len(check("89abcdef0", COMMIT).calls), 2)  # windows.py knows the commit of its own run
        with self.assertRaisesRegex(windows.Stop, "the package of commit 89abcdef0 "):
            check("89abcdef0")
        # Also if a test build of the changed tree wrote the same label into the stamp.
        windows.game_pair(COMMIT + "-changed", self.repo, write=True, release=True)
        with self.assertRaisesRegex(windows.Stop, "the tree has changes"):
            check(COMMIT + "-changed")
        self.stamp_release()
        # Also with the right commit, a program of another build is refused.
        (self.out / windows.NAME / "program/conker.exe").write_bytes(program("release") + b" of another build")
        with self.assertRaisesRegex(windows.Stop, "is not the release program"):
            check(COMMIT)

    def test_main_stamps_after_the_builds_and_before_the_tool(self):
        order, write = [], romrelease.write_stamp

        def make(built, out, *_, **__):
            order.append("tool")
            Path(out).write_bytes(program("release"))
            return {"tool": 0, "search": 0, "sha256": ""}
        with self.package(FakeTool()), \
                patch.object(windows, "build_release", side_effect=lambda: order.append("build")), \
                patch.object(romrelease, "write_stamp", side_effect=lambda *a: order.append("stamp") or write(*a)), \
                patch.object(romrelease, "make", side_effect=make), \
                patch.object(windows, "check"):
            windows.main()
        # The second stamp, after make_release and check_play, names the release programs too.
        self.assertEqual(order, ["build", "stamp", "tool", "tool", "stamp"])
        stamp = (self.repo / windows.GAME[0] / "package-stamp.txt").read_text()
        self.assertTrue(all(str(self.repo / windows.release_paths(n)[2]) in stamp for n in windows.RELEASE))


class ReleaseRecord(Repository):
    """A release names no commit, so windows.py --check compares it with the record of the run that made it."""
    RELEASE = {**SETTINGS, "release": True}

    def setUp(self):
        super().setUp()
        self.files["README.txt"] = "port/package/README.txt"
        (self.repo / "port/package").mkdir(parents=True)
        self.readme("the first text")
        self.record = self.repo / windows.RECORD
        self.saved = self.repo / "saved" / windows.NAME

    def readme(self, text):
        (self.repo / "port/package/README.txt").write_text(text)

    def run_main(self, *words, settings=None, commit=COMMIT):
        with self.package(FakeTool(), *words, settings=settings or self.RELEASE, commit=commit), \
                patch.object(windows, "unpack_exe", side_effect=lambda exe, work: shutil.copytree(
                    exe.parent / windows.NAME, work, dirs_exist_ok=True)):
            windows.main()

    def save(self):
        """Keep a copy of the package of the last run."""
        shutil.copytree(self.out, self.saved.parent)
        return self.saved, self.saved.parent / "Sloprano64-1.0.0.exe"

    def test_the_record_names_the_commit_and_each_file_and_is_not_in_the_package(self):
        self.run_main()
        folder, program = self.save()
        rows = [line.split(" ") for line in self.record.read_text().splitlines()]
        self.assertEqual(rows[0], ["commit", COMMIT])
        self.assertEqual({row[2]: row[1] for row in rows[1:] if row[0] == "file"},
                         {name: hashlib.sha256((folder / name).read_bytes()).hexdigest() for name in self.files})
        self.assertEqual(rows[-1], ["finished", hashlib.sha256(program.read_bytes()).hexdigest(), program.name])
        self.assertEqual({p.relative_to(folder).as_posix() for p in folder.rglob("*") if p.is_file()}, set(self.files))
        for path in folder.rglob("*"):
            self.assertFalse(path.is_file() and COMMIT.encode() in path.read_bytes(), path)
        for checked in folder, program, self.out / windows.NAME:
            self.run_main("--check", checked)

    def test_an_older_release_with_the_same_programs_is_refused(self):
        self.run_main()
        saved = self.save()
        self.readme("the second text")
        self.run_main(commit="89abcdef0")
        for checked in saved:
            with self.subTest(checked.name):
                with self.assertRaisesRegex(windows.Stop, "These files differ: README.txt"):
                    self.run_main("--check", checked, commit="89abcdef0")
                with self.assertRaisesRegex(windows.Stop, f"of commit 89abcdef0, and the checkout is of commit {COMMIT}"):
                    self.run_main("--check", checked)
        self.run_main("--check", self.out / windows.NAME, commit="89abcdef0")

    def test_a_changed_checkout_is_refused_after_a_test_build_of_it(self):
        self.run_main()
        saved = self.save()
        changed = COMMIT + "-changed"
        self.run_main(settings=SETTINGS, commit=changed)
        for checked in saved:
            with self.subTest(checked.name), self.assertRaisesRegex(windows.Stop, "the tree has changes"):
                self.run_main("--check", checked, commit=changed)
        with self.assertRaisesRegex(windows.Stop, "the tree has changes"):
            self.run_main(commit=changed)
        self.run_main("--check", self.out / windows.NAME, settings=SETTINGS, commit=changed)  # a test package can be of it

    def test_a_changed_file_or_another_exe_is_refused(self):
        self.run_main()
        folder, program = self.save()
        program.write_bytes(b"MZ another")
        for checked in folder, program:
            with self.subTest(checked.name), self.assertRaisesRegex(windows.Stop, "1.0.0.exe is not the file that the last run"):
                self.run_main("--check", checked)
        with contextlib.chdir(folder), self.assertRaisesRegex(windows.Stop, "1.0.0.exe is not the file that the last run"):
            self.run_main("--check", ".")  # the .exe beside the folder counts here too
        program.write_bytes(b"MZ")
        with contextlib.chdir(folder):
            self.run_main("--check", ".")
        program = program.rename(program.with_name("Sloprano64-other.exe"))  # the record has no such name
        with self.assertRaisesRegex(windows.Stop, "other.exe is not the file that the last run"):
            self.run_main("--check", program)
        program.unlink()
        self.run_main("--check", folder)
        (folder / "more.txt").write_text("x")
        with self.assertRaisesRegex(windows.Stop, "These files differ: more.txt"):
            self.run_main("--check", folder)

    def test_a_run_that_stops_leaves_no_record(self):
        self.run_main()
        folder, _ = self.save()
        with patch.object(windows, "make", side_effect=windows.Stop("a stop")), self.assertRaisesRegex(windows.Stop, "a stop"):
            self.run_main()
        self.assertFalse(self.record.exists())
        with self.assertRaisesRegex(windows.Stop, "package-files.txt is missing: no finished run"):
            self.run_main("--check", folder)

    def test_a_tree_that_changes_during_the_run_makes_no_release(self):
        states = iter([COMMIT, COMMIT, COMMIT + "-changed"])
        with self.package(FakeTool(), settings=self.RELEASE), \
                patch.object(windows, "version", side_effect=lambda full=False: next(states)), \
                self.assertRaisesRegex(windows.Stop, "the tree changed during the run"):
            windows.main()
        self.assertEqual((self.record.exists(), list(self.out.glob("*.exe"))), (False, []))


class PlayChecks(Repository):
    """The checks of port/rt64/build-windows.sh for the conker-play.exe that the package ships."""

    def test_the_checks_of_build_windows(self):
        built, _, release = (self.repo / p for p in windows.release_paths("program/conker-play.exe"))
        release.write_bytes(program("release"))
        calls = []

        def run(command, **_):
            calls.append([str(w) for w in command])
            return subprocess.CompletedProcess(command, 0, "")
        with patch.object(windows.subprocess, "run", run), patch.object(romrelease, "only_tables") as only, \
                patch("sys.stdout", io.StringIO()):
            windows.check_play(self.args(), self.repo)
        only.assert_called_once_with(built.read_bytes(), release.read_bytes(), self.args().rom)
        (command,) = calls
        self.assertEqual(command[:2], ["flock", str(self.repo / "port/build/wine.lock")])
        script = command[command.index("-c") + 1]
        self.assertIn("llvm-readobj --coff-imports", script)
        self.assertIn("conker-gpu.dll stub-gpu.dll stub-old.dll stub-other.dll windows_gpu.exe", script)
        self.assertEqual(command[-4:-1], [str(release), str(built), str((self.repo / "port/build/rt64").resolve())])
        self.assertTrue(command[-1].endswith("port/rt64/conker/test/play_start.py"))
        # The same checks as build-windows.sh.
        rt64 = (PORT / "rt64/build-windows.sh").read_text()
        self.assertIn('kernel32|api-ms-win-(crt|core)-[a-z0-9-]+)\\.dll$', rt64)
        self.assertIn('play_start.py" "$game/conker-play.exe" conker-gpu.dll stub-gpu.dll \\\n        stub-old.dll '
                      'stub-other.dll windows_gpu.exe', rt64)

    def test_a_failed_check_stops(self):
        release = self.repo / windows.release_paths("program/conker-play.exe")[2]
        release.write_bytes(program("release"))
        failed = subprocess.CompletedProcess([], 1, "conker-play.exe imports another DLL: user32.dll")
        with patch.object(windows.subprocess, "run", return_value=failed), patch.object(romrelease, "only_tables"), \
                self.assertRaisesRegex(windows.Stop, "the checks of build-windows.sh .* failed:\n.*user32.dll"):
            windows.check_play(self.args(), self.repo)
        with patch.object(romrelease, "only_tables", side_effect=romequal.Stop("it differs")), \
                self.assertRaisesRegex(windows.Stop, "conker-play-release.exe: it differs"):
            windows.check_play(self.args(), self.repo)

    def test_make_has_no_switch_for_the_search(self):
        """The release search always runs, so make has no switch for it."""
        self.assertNotIn("release_search", inspect.signature(romrelease.make).parameters)

    def test_the_package_runs_them(self):
        with self.package(FakeTool()), patch.object(windows, "check_play") as play:
            windows.main()
        play.assert_called_once()

    def test_a_stop_of_the_checks_removes_the_release_programs(self):
        """If check_play stops, no release program stays at its release path."""
        with self.package(FakeTool()) as build, \
                patch.object(windows, "check_play", side_effect=windows.Stop("imports another DLL")), \
                self.assertRaisesRegex(windows.Stop, "imports another DLL"):
            windows.main()
        build.assert_not_called()
        self.assertEqual([p.name for p in self.repo.rglob("*") if p.name.endswith(("-release.exe", ".part"))], [])


class Make(unittest.TestCase):
    """romrelease.make, with the real tool where it stops early."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.built = self.folder / "conker-built"
        self.built.write_bytes(program("built"))
        self.out = self.folder / "conker"

    def make(self, out=None, rom="rom", **kwargs):
        kwargs.setdefault("game", (self.folder / "linux-conker", self.folder / "linux-conker.map"))
        with patch("sys.stdout", io.StringIO()), patch.object(romrelease, "loads", return_value=1):
            return romrelease.make(self.built, out or self.out, rom, self.folder / "assets", **kwargs)

    def test_the_real_tool_stops_and_nothing_is_written(self):
        """romtables.py itself, on a file that is no ELF or PE program: status 2, then no OUT and no OUT.part."""
        self.built.write_bytes(program("built", head=b"NO"))
        with self.assertRaisesRegex(romequal.Stop, r"the ROM table tool stopped \(status 2\), so it is not packaged:"
                                                   r"\n  romtables: the program is not an ELF or a PE file"):
            self.make(logs=self.folder / "logs")
        self.assertEqual(sorted(p.name for p in self.folder.iterdir()), ["conker-built", "logs"])
        self.assertIn("not an ELF or a PE file", (self.folder / "logs/conker.tool.log").read_text())

    def test_a_found_run_leaves_no_release_program(self):
        with patch.object(romrelease, "run", FakeTool(search=1)), \
                self.assertRaisesRegex(romequal.Stop, "the release search found runs"):
            self.make()
        self.assertEqual(sorted(p.name for p in self.folder.iterdir()), ["conker-built"])

    def test_a_check_program_from_the_tool_is_refused(self):
        with patch.object(romrelease, "run", FakeTool(kind="check")), \
                self.assertRaisesRegex(romequal.Stop, "is the check program, not the release program"):
            self.make()
        self.assertFalse(self.out.exists())

    def test_the_release_program_after_both_passes(self):
        tool = FakeTool()
        with patch.object(romrelease, "run", tool):
            times = self.make()
        self.assertEqual(self.out.read_bytes(), program("release"))
        self.assertEqual(set(times), {"tool", "search", "sha256"})
        self.assertEqual(times["sha256"], hashlib.sha256(program("release")).hexdigest())
        self.assertEqual(["--search" in c for c in tool.calls], [False, True])
        self.assertEqual(tool.calls[1][7], str(self.out) + ".part")
        self.assertEqual(self.built.read_bytes(), program("built"))
        # The tool and the search get the pair, and the tool writes its variables report into the logs.
        pair = ["--game-elf", str(self.folder / "linux-conker"), "--game-map", str(self.folder / "linux-conker.map")]
        self.assertEqual([c[c.index("--game-elf"):c.index("--game-elf") + 4] for c in tool.calls], [pair, pair])
        self.assertNotIn("--variables-report", tool.calls[0])
        tool = FakeTool()
        with patch.object(romrelease, "run", tool):
            self.make(logs=self.folder / "logs")
        at = tool.calls[0].index("--variables-report")
        self.assertEqual(tool.calls[0][at + 1], str(self.folder / "logs/conker.vars.tsv"))

    def test_the_tool_needs_the_linux_conker(self):
        """Without the pair make stops before it deletes or runs anything, and the command line refuses BUILT OUT."""
        self.out.write_bytes(b"an earlier release program")
        tool = FakeTool()
        for game in None, (self.folder / "linux-conker", None), (None, self.folder / "linux-conker.map"):
            with self.subTest(game), patch.object(romrelease, "run", tool), \
                    self.assertRaisesRegex(romequal.Stop, "needs the Linux conker of the same commit and its GNU "
                                                          "ld map"):
                self.make(game=game)
        self.assertEqual(tool.calls, [])
        self.assertEqual(self.out.read_bytes(), b"an earlier release program")
        for given in [], ["--game-elf", "c"], ["--game-map", "m"]:
            with self.subTest(given), patch("sys.stderr", io.StringIO()) as err, self.assertRaises(SystemExit) as end:
                romrelease.main(["--rom", "r", "--extracted", "x", *given, str(self.built), str(self.out)])
            self.assertEqual(end.exception.code, 2)
            self.assertIn("BUILT and OUT need --game-elf and --game-map", err.getvalue())

    def test_an_output_that_is_an_input_deletes_nothing(self):
        """OUT may not be BUILT, the ROM (also under another name: a hard link), the map or a file of the extract.
        romrelease stops before it deletes anything."""
        rom, mapfile = self.folder / "rom.z64", self.folder / "conker.map"
        rom.write_bytes(b"the rom")
        mapfile.write_text("a map\n")
        os.link(rom, self.folder / "rom-link.z64")
        (self.folder / "assets/rzip").mkdir(parents=True)
        tool = FakeTool()
        cases = [(self.built, "the built program"), (rom, "the ROM"), (self.folder / "rom-link.z64", "the ROM"),
                 (mapfile, "the map"), (self.folder / "assets/rzip/0000.bin", "in the extract"),
                 (self.folder / "linux-conker", "the Linux conker"),
                 (self.folder / "linux-conker.map", "the GNU ld map of the Linux conker")]
        for out, what in cases:
            with self.subTest(out.name), patch.object(romrelease, "run", tool), \
                    self.assertRaisesRegex(romequal.Stop, f"is {what}"):
                self.make(out=out, rom=rom, mapfile=mapfile)
        # OUT.part may not be an input either.
        part = self.folder / "x.part"
        with patch.object(romrelease, "run", tool), self.assertRaisesRegex(romequal.Stop, "is the built program"):
            self.built.rename(part)
            self.built = part
            self.make(out=self.folder / "x", rom=rom, mapfile=mapfile)
        self.assertEqual(tool.calls, [])
        self.assertEqual(part.read_bytes(), program("built"))
        self.assertEqual(rom.read_bytes(), b"the rom")
        self.assertEqual(mapfile.read_text(), "a map\n")

    def test_the_tool_takes_only_a_built_program(self):
        for kind in "check", "release":
            self.built.write_bytes(program(kind))
            with self.subTest(kind), self.assertRaisesRegex(romequal.Stop, f"is a {kind} program"):
                self.make()
        self.built.write_bytes(b"\x7fELF" + bytes(100))
        with self.assertRaisesRegex(romequal.Stop, "built without PORT_ROM_TABLES"):
            self.make()

    def test_the_states_of_a_map(self):
        self.assertEqual([romrelease.state(program(k)) for k in ("built", "check", "release")],
                         ["built", "check", "release"])
        bad = bytearray(program("release"))
        struct.pack_into("<I", bad, 64 + 24, 0)  # filled and zeroed, but no entries
        with self.assertRaisesRegex(romequal.Stop, "which romtables.py never writes"):
            romrelease.state(bytes(bad))

    def test_the_command_line_checks_the_sources(self):
        with patch("sys.stderr", io.StringIO()) as err:
            self.assertEqual(romrelease.main(["--rom", str(self.folder / "none.z64"), "--extracted", "x",
                                              "--sources"]), 1)
        self.assertIn("romrelease: STOP: the release programs need the US ROM", err.getvalue())



class Loads(unittest.TestCase):
    """romrelease.loads, the loader of port/src/data/romtables.c in Python, on a made-up program and ROM."""
    MAP, HOME = 0x100, 0x10000  # the file offset of the map, the address of the file's first byte

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.rom = Path(folder.name) / "rom.z64"
        # Made-up bytes: a ROM part (run 0, width 4 so its groups of 4 bytes turn round) and a packed stream (run 1).
        self.raw = bytes(range(64)) + bytes(range(100, 200))
        packer = zlib.compressobj(9, zlib.DEFLATED, -15)
        packed = packer.compress(self.raw) + packer.flush()
        rom = bytearray(0x2000)
        rom[0x400:0x440] = bytes(range(200, 264 - 8)) + bytes(8)
        rom[0x1000:0x1000 + len(packed)] = packed
        self.rom.write_bytes(bytes(rom))
        swapped = bytes(rom[o - o % 4 + 3 - o % 4] for o in range(0x404, 0x404 + 40))
        streamed = self.raw[10:10 + 50]
        data = bytearray(0x1000)
        romtables.HEADER.pack_into(data, self.MAP, romtables.MAGIC, romtables.VERSION, 8, 2,
                                   romtables.FILLED | romtables.ZEROED, 1, self.HOME + self.MAP)
        base = self.MAP + romtables.HEADER.size
        romtables.STREAM.pack_into(data, base, 0x1000, len(packed), len(self.raw), romtables.fnv(packed))
        entries = base + romtables.STREAMS * romtables.STREAM.size
        romtables.ENTRY.pack_into(data, entries, self.HOME + 0x800, 40, 0x404, 0, 4, 1, 0, romtables.fnv(swapped))
        romtables.ENTRY.pack_into(data, entries + romtables.ENTRY.size, self.HOME + 0x900, 50, 10, 1, 1, 1, 0,
                                  romtables.fnv(streamed))
        self.data, self.entries = data, entries
        # The built program: the release program before the tool, with the table bytes and no map.
        built = bytearray(data)
        built[0x800:0x800 + 40], built[0x900:0x900 + 50] = swapped, streamed
        built[self.MAP:entries + 8 * romtables.ENTRY.size] = bytes(entries + 8 * romtables.ENTRY.size - self.MAP)
        romtables.HEADER.pack_into(built, self.MAP, romtables.MAGIC, romtables.VERSION, 8, 0, 0, 0,
                                   self.HOME + self.MAP)  # the empty map that the build writes
        self.built = built
        self.places = [romtables.Region(".rdata", 0, len(data), self.HOME, "r")]

    def loads(self, data=None):
        return romrelease.loads(data or self.data, self.rom, self.places)

    def test_a_map_that_loads(self):
        self.assertEqual(self.loads(), 2)

    def test_a_map_that_lost_runs(self):
        """The count of runs lowered from eight to one passed both searches."""
        bad = bytearray(self.data)
        struct.pack_into("<I", bad, self.MAP + 16 + 8, 1)
        with self.assertRaisesRegex(romequal.Stop, "has 1 runs and 1 streams, but its slots after them are not empty"):
            self.loads(bad)

    def test_a_run_that_is_not_zero(self):
        bad = bytearray(self.data)
        bad[0x900 + 7] = 1
        with self.assertRaisesRegex(romequal.Stop, r"run 1 of its map \(0x32 bytes at 0x10900\) is not zero"):
            self.loads(bad)

    def test_another_rom(self):
        rom = bytearray(self.rom.read_bytes())
        rom[0x410] ^= 1
        self.rom.write_bytes(bytes(rom))
        with self.assertRaisesRegex(romequal.Stop, r"run 0 of its map .* does not equal its source in this ROM"):
            self.loads()
        rom[0x1003] ^= 1
        self.rom.write_bytes(bytes(rom))
        with self.assertRaisesRegex(romequal.Stop, "stream 0 of its map is not in this ROM"):
            self.loads()

    def test_flags_home_and_places(self):
        for field, value, why in ((16 + 12, romtables.FILLED, "flags 0x1"), (16 + 8, 0, "0 runs"),
                                  (40, 0x1234, "not its link address")):
            bad = bytearray(self.data)
            struct.pack_into("<Q" if field == 40 else "<I", bad, self.MAP + field, value)
            with self.subTest(why), self.assertRaisesRegex(romequal.Stop, why):
                self.loads(bad)
        bad = bytearray(self.data)
        struct.pack_into("<Q", bad, self.entries, self.HOME + 0x2000)  # outside the file
        with self.assertRaisesRegex(romequal.Stop, "run 0 of its map is not valid"):
            self.loads(bad)

    def test_a_byte_swapped_rom(self):
        """loads reads the ROM as romtables.py does, so a .v64 ROM (bytes swapped in pairs) loads too."""
        rom = bytearray(self.rom.read_bytes())
        rom[0:4] = b"\x80\x37\x12\x40"  # the first word of a big-endian (.z64) ROM
        self.rom.write_bytes(bytes(rom))
        self.assertEqual(self.loads(), 2)
        swapped = bytearray(len(rom))
        swapped[0::2], swapped[1::2] = rom[1::2], rom[0::2]
        self.rom = self.rom.with_suffix(".v64")
        self.rom.write_bytes(bytes(swapped))
        self.assertEqual(self.loads(), 2)

    def test_only_the_tables_differ(self):
        """The release program, loaded, equals its built program outside the map."""
        built = bytearray(self.built)
        with patch.object(romrelease, "regions", return_value=self.places):
            romrelease.only_tables(bytes(built), bytes(self.data), self.rom)
            built[0x700] ^= 1  # code
            with self.assertRaisesRegex(romequal.Stop, "after loading it differs from its built program at 0x700, "
                                                       "outside the map"):
                romrelease.only_tables(bytes(built), bytes(self.data), self.rom)
            with self.assertRaisesRegex(romequal.Stop, "and its built program 4097"):
                romrelease.only_tables(bytes(self.built) + b"\0", bytes(self.data), self.rom)

    def forged(self, at):
        """The release program with one more run of 32 bytes at the file offset at, zero in the program, whose hash
        and source (the ROM at 0x400) are right: the loader would write it. The runs stay in address order."""
        data = bytearray(self.data)
        data[at:at + 32] = bytes(32)
        source = romequal.gamedatacheck.rom_bytes(self.rom)[0x400:0x420]
        made = bytes(source[o - o % 4 + 3 - o % 4] for o in range(32))
        size = romtables.ENTRY.size
        runs = [data[self.entries + i * size:self.entries + (i + 1) * size] for i in range(2)]
        forged = romtables.ENTRY.pack(self.HOME + at, 32, 0x400, 0, 4, 1, 0, romtables.fnv(made))
        runs = [forged] + runs if at < 0x800 else runs + [forged]
        data[self.entries:self.entries + 3 * size] = b"".join(runs)
        struct.pack_into("<I", data, self.MAP + 16 + 8, 3)
        return bytes(data)

    def test_a_forged_run_over_code(self):
        """The spans of only_tables come from the release program's own map. A run that zeroes 32 bytes of
        code, with a right hash and source, passed only_tables and check_shipped. Now its section stops it, and in a
        section of data its bytes must be those of the built program."""
        code = [romtables.Region(".text", 0, 0x600, self.HOME, "x"),
                romtables.Region(".rdata", 0x600, len(self.data), self.HOME + 0x600, "r")]
        text = r"run 0 of its map \(0x20 bytes at 0x10040\) lies in .text \(x\)"
        with patch.object(romrelease, "regions", return_value=code), self.assertRaisesRegex(romequal.Stop, text):
            romrelease.only_tables(bytes(self.built), self.forged(0x40), self.rom)
        other = r"the loader writes other bytes at 0xa00 \(0x20 bytes\) than its built program holds there"
        with patch.object(romrelease, "regions", return_value=self.places), \
                self.assertRaisesRegex(romequal.Stop, other):
            romrelease.only_tables(bytes(self.built), self.forged(0xa00), self.rom)

    def test_a_map_moved_from_its_place(self):
        """The map moved back by 0x40 with home rewritten loads in Python, and its span excuses the
        changed bytes under it. The C loader reads the map only at port_romTablesMap, the place of the built map."""
        size = self.entries + 8 * romtables.ENTRY.size - self.MAP
        moved = bytearray(self.data)
        moved[self.MAP - 0x40:self.MAP - 0x40 + size] = self.data[self.MAP:self.MAP + size]
        moved[self.MAP - 0x40 + size:self.MAP + size] = self.built[self.MAP - 0x40 + size:self.MAP + size]
        struct.pack_into("<Q", moved, self.MAP - 0x40 + 40, self.HOME + self.MAP - 0x40)
        with patch.object(romrelease, "regions", return_value=self.places):
            self.assertEqual(romrelease.loads(bytes(moved), self.rom), 2)  # it loads in Python
            with self.assertRaisesRegex(romequal.Stop, "its map is at 0xc0, and the map of its built program at 0x100"):
                romrelease.only_tables(bytes(self.built), bytes(moved), self.rom)

    def test_pads_and_the_readonly_flag(self):
        """The pad bytes of the header and of a run are zero, and a run has READONLY exactly where its
        section is not writable."""
        for at, value, places, why in ((self.MAP + 36, 1, self.places, "not the map of a release program"),
                                       (self.entries + 19, 1, self.places, "run 0 of its map is not valid"),
                                       (self.entries + 18, 0, self.places, r"lies in .rdata \(r\) with the flags 0x0"),
                                       (self.entries + 18, 3, self.places, r"with the flags 0x3"),
                                       (None, None, [romtables.Region(".data", 0, len(self.data), self.HOME, "rw")],
                                        r"lies in .data \(rw\) with the flags 0x1")):
            bad = bytearray(self.data)
            if at is not None:
                bad[at] = value
            with self.subTest(why), self.assertRaisesRegex(romequal.Stop, why):
                romrelease.loads(bytes(bad), self.rom, places)

    def test_check_shipped_with_the_rom_loads_the_program(self):
        with patch.object(romrelease, "regions", return_value=self.places):
            romrelease.check_shipped("program/conker.exe", bytes(self.data), self.rom)
            bad = bytearray(self.data)
            bad[0x800] = 1
            with self.assertRaisesRegex(romequal.Stop, "program/conker.exe does not load as a release program: run 0"):
                romrelease.check_shipped("program/conker.exe", bytes(bad), self.rom)


class LinuxBuild(unittest.TestCase):
    """port/package/release/build.sh around romrelease.py, with a stand-in of romrelease.py."""
    SCRIPT = PORT / "package/release/build.sh"

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.port = Path(folder.name) / "port"
        (self.port / "package/release").mkdir(parents=True)
        shutil.copy(self.SCRIPT, self.port / "package/release/build.sh")
        self.out = self.port / "build/release"
        self.out.mkdir(parents=True)

    def stand_in(self, refuse):
        """romrelease.py: --sources fails if refuse is "sources"; making refuses the programs named in refuse."""
        (self.port / "package/romrelease.py").write_text(
            "import sys, shutil\n"
            f"refuse = {refuse!r}\n"
            "if '--sources' in sys.argv:\n"
            "    sys.exit(1 if refuse == 'sources' else 0)\n"
            "built, out = sys.argv[-2:]\n"
            "if any(out.endswith(r) for r in refuse):\n"
            "    sys.exit(1)\n"
            "shutil.copy(built, out)\n")

    def test_a_refused_rom_leaves_no_manifest(self):
        """The manifest of an earlier build goes before the check of the ROM and the extract can stop the build."""
        self.stand_in("sources")
        (self.out / "MANIFEST.txt").write_text("an earlier build\n")
        done = subprocess.run(["bash", self.port / "package/release/build.sh", "--rom", "none.z64"],
                              capture_output=True, text=True)
        self.assertEqual(done.returncode, 1)
        self.assertFalse((self.out / "MANIFEST.txt").exists())

    def test_a_refused_program_leaves_no_program_at_a_shipping_path(self):
        """Step 3b of build.sh: when the tool refuses strict/conker, conker-play of the build does not stay at its
        shipping path either."""
        text = self.SCRIPT.read_text()
        step = text[text.index("# 3b."):text.index("# 4.")]
        for refuse in (["strict/conker"], ["rt64/game/conker-play"]):
            for program in "strict/conker", "rt64/game/conker-play":
                (self.out / program).parent.mkdir(parents=True, exist_ok=True)
                (self.out / program).write_bytes(b"built")
                (self.out / (program + "-built")).unlink(missing_ok=True)
            self.stand_in(refuse)
            done = subprocess.run(["bash", "-c", "set -euo pipefail\n" + step, "bash"], capture_output=True,
                                  text=True, env=dict(os.environ, port=str(self.port), out=str(self.out),
                                                      rom="rom", extracted="assets"))
            with self.subTest(refuse[0]):
                self.assertEqual(done.returncode, 1)
                self.assertIn(f"refused {refuse[0]}", done.stderr)
                for program in "strict/conker", "rt64/game/conker-play":
                    self.assertFalse((self.out / program).exists(), program)
                    self.assertEqual((self.out / (program + "-built")).read_bytes(), b"built")


if __name__ == "__main__":
    unittest.main()
