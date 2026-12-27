#!/usr/bin/env python3
"""Make the Windows package, the single .exe, from the finished builds..

    port/package/windows.py --rom ROM --extracted DIR [--out DIR]
    port/package/windows.py --rom ROM --extracted DIR --check FOLDER_OR_EXE

Run it on the host, after port/rt64/build-windows.sh, port/front/build.sh --windows, port/launcher/sdl/build.sh --windows
and port/package/maps.sh (port/docs/packaging.md, "The Windows package"). windows-files.tsv names each file and its source. The game programs of the package are release
programs (ADR 0025): the script builds conker.exe and conker-play.exe with the CMake option PORT_ROM_TABLES in trees of
their own (RELEASE), with the options of the gated trees, and makes each release program with romrelease.py (the ROM
table tool romtables.py). romrelease.py checks that each loads, and searches it, before it gives it its name. The script
needs the US ROM and the whole extract for that, and stops with a message without them. It first makes the folder
port/build/package/Sloprano64/ and checks it. Then it makes the single .exe from it (single_exe.py,
port/package/starter/starter.c): port/build/package/Sloprano64-VERSION-test.COMMIT.exe for a test package,
Sloprano64-VERSION.exe for a release. Its payload holds the files of the folder, with program/ as the top of the runtime
folder. With --check it makes nothing and tests a package folder or a single .exe. A release names no commit. So the
script writes the full commit and the SHA-256 of each file into port/build (RECORD) when a package is finished, and
--check takes a release only if this record names the commit of the checkout and the same files. The script stops if:
- the list names a file of Python or SDL2.dll (check_no_python): the native launcher sloprano64.exe starts the game,
- a program is older than its sources: an old presenter does not know a new setting, and it says nothing,
- a file of the list is missing, or the folder holds a file that the list does not name,
- a file holds a path of this machine, or a folder with the name of its user. Both slashes count, in UTF-8 and UTF-16,
- a file holds game data,
- a program holds a link time, so another build of the same commit would differ (check_link_time),
- a game program of the package is not a release program (its map is empty, or it is a check program), it does not load
  as the loader loads it (romrelease.loads), the ROM table tool stops on it, or the release search of romtables.py finds
  a run of 31 bytes or more in it outside the allow list (the five tables of the inflate) or a string that the string
  pass would take,
- a program links an object of SDL's libm and the list has no licenses/SDL2-libm-Sun.txt, or the other way round,
- the .exe's payload is not exactly the files of the folder, the .exe does not hold the payload's SHA-256, or the start
  program itself holds a path of this machine or game data.

release.ini gives the version, the copyright holder of licenses/Sloprano64.txt and release = false or true. A test
package (false) keeps the line of NOTICE.txt that says that it is a private test version, and accepts the rows of
known-tables.tsv with the mark "owner" or "test". A release (true) leaves that line out, accepts only the
"owner" rows, and needs a tree without changes, also for --check.

The link maps of the programs come from the game build and port/package/maps.sh, so run that first. maps.sh also writes
the SHA-256 of the program and of its map, and a map counts only for the program with those bytes. The maps tell whether a
program holds SDL's libm, whose files carry a notice of Sun Microsystems that SDL's license text does not hold.

The game data check needs the ROM and its unpacked files (`make extract` writes assets/). Text files get every test of
port/tools/gamedatacheck.py. For the programs that tool would only say "binary", so this script searches their raw
bytes for copies with romequal.py, the one search of all packages. A copied run of 63 bytes or more is found if it
holds a whole window that a source indexes: a window at a multiple of 32 in that source, with 4 or more different byte
values (romequal.py). The search has overlaps, so it also finds a run that starts inside another run.
known-tables.tsv lists each run that is accepted, and any other run stops the script. The game programs ship as
release programs, whose runs of the game's tables are zero, so the list names only runs of the other programs.
romequal.py says what the search cannot find.
"""
import argparse
import getpass
import hashlib
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
sys.path.insert(0, str(HERE.parent / "tools"))
import gamedatacheck
import romequal
import romrelease
import single_exe
# The search lives in romequal.py. These names stay here for tables.py and the other tools that import windows.
from romequal import Stop, swapped, game_index, short, copied_runs, read_tables  # noqa: F401

NAME = "Sloprano64"
# The package holds no Python. The Wine tests of the native launcher compare it with Python
# play and start.py through this pinned embeddable Python, which is never part of a package.
# A script can read these three lines, so they keep their form (port/tests/test_package.py).
# https://www.python.org/ftp/python/3.12.10/python-3.12.10-embed-amd64.zip
PYTHON = REPO / "port/build/win-python/python.zip"
PYTHON_SHA256 = "4acbed6dd1c744b0376e3b1cf57ce906f9dc9e95e68824584c8099a63025a3c3"
PROGRAMS = (".exe", ".dll")
# What the package must not hold: a file of Python (a script, a module, the interpreter, the play script) and
# SDL2.dll, which only Python's sound and controller code loaded. The launcher links SDL statically.
NOT_IN_PACKAGE = re.compile(r"(?:^|/)(?:[^/]*\.(?:py|pyc|pyd|pth|cat)|python[^/]*|play|SDL2\.dll)$", re.I)
# The game programs of the package are release programs (ADR 0025). Each is built with PORT_ROM_TABLES=ON in a tree of
# its own, with the CMake options of its gated tree (port/docs/packaging.md, port/rt64/build-windows.sh): {package path: (tree,
# target, the options beside WINDOWS_OPTIONS)}. The build writes TREE/TARGET.exe and its link map TREE/TARGET.map,
# romrelease.py writes the release program TREE/TARGET-release.exe, which windows-files.tsv names.
WINDOWS_OPTIONS = ("-G", "Ninja", "-DCMAKE_TOOLCHAIN_FILE={port}/toolchain/windows/x86_64-w64-mingw32.cmake",
                   "-DCMAKE_BUILD_TYPE=Release", "-DPORT_64BIT=ON")
RELEASE = {"program/conker.exe": ("port/build/win-clang-release-64-rt", "conker", ()),
           "program/conker-play.exe": ("port/build/rt64/game-windows-rt", "conker-play", ("-DPORT_RT64_INPROC=ON",))}
# The Linux conker with the option, and its GNU ld map: the variable pass of the ROM table tool reads the game's
# variables from them. build_release builds it in this run, with the options of the release image's strict
# tree. main writes the stamp: the commit and the SHA-256 of it, its map and the built game programs. The tool and the
# search take the pair only if the stamp names the commit of the package (check_release) and the files are
# unchanged, so a conker of another commit never gives the variables (romrelease.check_stamp).
GAME = ("port/build/cmake-clang-release-64-rt",
        ("-G", "Ninja", "-DCMAKE_C_COMPILER=clang", "-DCMAKE_BUILD_TYPE=Release", "-DPORT_64BIT=ON",
         "-DPORT_ROM_TABLES=ON"))


def game_pair(commit, repo=None, write=False, release=False):
    """(the Linux conker, its GNU ld map) of GAME, checked against the stamp of COMMIT. The stamp also names the built
    programs and their lld maps, and with release the release programs (main stamps again after make_release, since
    version() gives one label to every dirty tree). write: write the stamp first."""
    repo = repo or REPO
    tree = repo / GAME[0]
    pair = (tree / "conker", tree / "conker.map")
    files = [*pair, *(repo / path for name in RELEASE for path in release_paths(name)[:2 + release])]
    if write:
        romrelease.write_stamp(tree / "package-stamp.txt", commit, files)
    romrelease.check_stamp(tree / "package-stamp.txt", commit, files)
    return pair


def release_paths(name):
    """(built program, its link map, release program) of a game program of the package, relative to the repository."""
    tree, target, _ = RELEASE[name]
    return f"{tree}/{target}.exe", f"{tree}/{target}.map", f"{tree}/{target}-release.exe"


# The record of the last package that main made here: the full commit and the SHA-256 of each file (romrelease.write_package).
RECORD = f"{GAME[0]}/package-files.txt"
# The link map of each native program: the game programs from their builds, the others from maps.sh.
MAPS = {**{Path(name).name: release_paths(name)[1] for name in RELEASE},
        **{name: f"port/build/package-maps/{name}.map"
           for name in ("conker-gpu.dll", "presenter.exe", "sloprano64.exe")}}
# The SDL source of port/front/build.sh. An object of its src/libm, also as a member of a static SDL library.
SDL = "port/build/front/SDL2-2.32.10"
SDL_LIBM = re.compile(r"(?:/src/libm/|SDL2[\w-]*\.a\()([eks]_\w+)\.c\.(?:obj|o)\b")
SUN = "licenses/SDL2-libm-Sun.txt"
# The line of NOTICE.txt that only a test package keeps.
TEST_LINE = "This package is a private test version. It is not published."


def read_list(path=HERE / "windows-files.tsv"):
    """{path in the package: source}"""
    rows = [line.split("\t") for line in path.read_text().splitlines() if line and not line.startswith("#")]
    files = dict(rows)
    if len(files) != len(rows):
        raise Stop(f"{path} names a file twice")
    return files


def version(full=False):
    """The commit of the checkout, 9 digits or all, with "-changed" if git sees a change or a new file."""
    def git(*args):
        return subprocess.run(["git", "-C", REPO, *args], check=True, capture_output=True, text=True).stdout.strip()
    return git("rev-parse", *([] if full else ["--short=9"]), "HEAD") + ("-changed" if git("status", "--porcelain") else "")


def need_clean(commit):
    """commit (version()), if it is that of a tree without changes. A release comes from a commit, and its check too."""
    if commit.endswith("-changed"):
        raise Stop("release.ini says release = true, and the tree has changes. A release comes from a commit.")
    return commit


def check_no_python(files):
    """The list names no file of Python and no SDL2.dll, by its name in the package or by its source: the native
    launcher took their place."""
    found = sorted(name for name, source in files.items()
                   if source.startswith("python:") or NOT_IN_PACKAGE.search(name) or NOT_IN_PACKAGE.search(source))
    if found:
        raise Stop(f"the package must hold no Python and no SDL2.dll, and the list names {found}")


def build_release(repo=None, jobs=6):
    """Build the game programs of RELEASE with PORT_ROM_TABLES=ON in the container of port/toolchain/windows, and
    compare the structs that conker-play.exe shares with conker-gpu.dll, as port/rt64/build-windows.sh does for its
    tree."""
    repo = repo or REPO
    port = repo / "port"
    for name, (tree, target, extra) in RELEASE.items():
        options = [option.format(port=port) for option in WINDOWS_OPTIONS] + list(extra) + ["-DPORT_ROM_TABLES=ON"]
        command = 'cmake -S "$1" -B "$2" "${@:5}" && cmake --build "$2" --target "$3" --parallel "$4"'
        run = subprocess.run([port / "toolchain/windows/run.sh", "nice", "bash", "-eu", "-c", command, "bash", port,
                              repo / tree, target, str(jobs), *options],
                             cwd=repo, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if run.returncode:
            raise Stop(f"{name}: the build of {target} with PORT_ROM_TABLES in {tree} failed:\n" + run.stdout[-1200:])
        print(f"built {tree}/{target}.exe with PORT_ROM_TABLES")
    command = 'cmake -S "$1" -B "$2" "${@:5}" && cmake --build "$2" --target "$3" --parallel "$4"'
    run = subprocess.run([port / "toolchain/run.sh", "nice", "bash", "-eu", "-c", command, "bash", port, repo / GAME[0],
                          "conker", str(jobs), *GAME[1]], cwd=repo, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True)
    if run.returncode:
        raise Stop(f"the build of the Linux conker with PORT_ROM_TABLES in {GAME[0]} failed:\n" + run.stdout[-1200:])
    print(f"built {GAME[0]}/conker with PORT_ROM_TABLES, for the variable pass")
    gpu = (repo / "port/build/rt64/conker-gpu.dll").resolve().parent
    tree = RELEASE["program/conker-play.exe"][0]
    run = subprocess.run([port / "toolchain/windows/run.sh", "python3", "-B", port / "tools/gpulayoutcheck.py",
                          repo / tree, gpu], cwd=repo, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if run.returncode:
        raise Stop(f"conker-play.exe of {tree} and conker-gpu.dll differ in a shared struct:\n" + run.stdout[-1200:])


def make_release(files, args, repo=None, commit=None):
    """Write the release program of each game program with romrelease.py: the ROM table tool, the loader check and the
    release search, on a staged file. A release program gets its name only after all pass, so a refused program never
    stands at the path that windows-files.tsv names, and the package folder is not made. Returns {package path:
    romrelease.make's {"tool", "search", "sha256"}}. If one program stops, no release program stays: a program of an
    earlier run at its release path is deleted as well, as package/release/build.sh does. Before that, the
    paths of both programs are checked: if a release path is an input, such as the ROM, nothing is deleted.
    The tool gets the Linux conker of COMMIT (game_pair).
    """
    repo = repo or REPO
    made, game = {}, game_pair(commit, repo)
    for name in RELEASE:
        built, mapfile, release = release_paths(name)
        if files.get(name) != release:
            raise Stop(f"windows-files.tsv must name the release program {release} for {name}, not {files.get(name)}")
        romrelease.distinct(repo / release, repo / (release + ".part"), repo / built, args.rom, repo / mapfile,
                            args.extracted, game)
    try:
        for name in RELEASE:
            built, mapfile, release = release_paths(name)
            made[name] = romrelease.make(repo / built, repo / release, args.rom, args.extracted, repo / mapfile,
                                         args.out / "romtables", game=game)
    except BaseException:
        remove_release(repo)
        raise
    return made


def remove_release(repo=None):
    """Delete the release programs at their release paths (make_release checked that none is an input)."""
    for name in RELEASE:
        ((repo or REPO) / release_paths(name)[2]).unlink(missing_ok=True)


def check_play(args, repo=None):
    """The checks of port/rt64/build-windows.sh for the conker-play.exe that the package ships:
    - the release program imports only kernel32.dll and api-ms-win DLLs (an import would load before main reserves
      the addresses of the game),
    - after the loader wrote its runs, it equals its built program outside the map (romrelease.only_tables),
    - and play_start.py starts the built program under Wine with conker-gpu.dll and the stub DLLs of that build: no
      DLL, a DLL without the end call, a DLL of another interface. play_start.py gives a text file as the ROM, so it
      cannot start the release program, which fills its tables from the ROM before it loads the DLL. By the second
      check the two programs have the same code.
    The Wine runs hold port/build/wine.lock, as build-windows.sh does."""
    repo = repo or REPO
    port = repo / "port"
    built, _, release = (repo / path for path in release_paths("program/conker-play.exe"))
    try:
        romrelease.only_tables(built.read_bytes(), release.read_bytes(), args.rom)
    except (Stop, romrelease.romtables.Stop) as error:
        raise Stop(f"{release}: {error}") from None
    gpu = (repo / "port/build/rt64/conker-gpu.dll").resolve().parent
    script = ('imports=$(llvm-readobj --coff-imports "$1" | sed -n "s/^ *Name: //p")\n'
              'other=$(grep -viE "^(kernel32|api-ms-win-(crt|core)-[a-z0-9-]+)\\.dll$" <<<"$imports" '
              '|| [[ $? == 1 ]])\n'
              'if [[ -z $imports || -n $other ]]; then echo "conker-play.exe imports another DLL: $other" >&2; '
              'exit 1; fi\n'
              'cd "$3"\n'
              'python3 -B "$4" "$2" conker-gpu.dll stub-gpu.dll stub-old.dll stub-other.dll windows_gpu.exe\n')
    run = subprocess.run(["flock", port / "build/wine.lock", port / "toolchain/windows/run.sh", "bash", "-eu", "-c",
                          script, "bash", release, built, gpu, port / "rt64/conker/test/play_start.py"],
                         cwd=repo, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if run.returncode:
        raise Stop(f"{release}: the checks of build-windows.sh for the release conker-play.exe failed:\n"
                   + run.stdout[-1200:])
    print(run.stdout.rstrip())
    print("conker-play.exe: imports only system DLLs, equals its built program outside the map once loaded, and the "
          "built program starts with the stub DLLs (play_start.py)")


def check_release(folder, files, args, repo=None, searched=None, commit=None):
    """Each game program of the package folder is a release program that loads (romrelease.check_shipped with the
    ROM), and the release search of romtables.py finds no run outside the allow list in it. searched: make_release's
    results of this run. A file with the SHA-256 of a program that make_release searched is not searched again. The
    search gets the Linux conker of the package's commit (game_pair). program/version.txt names it in a test package. For
    a release it is commit, or that of the checkout, which must have no changes. Each shipped program
    must be the release program of the stamp and equal its stamped built program outside the map
    (romrelease.only_tables).
    Returns {package path: seconds of the search}."""
    repo = repo or REPO
    times, game = {}, None
    for name in RELEASE:
        if name in files:
            data = (folder / name).read_bytes()
            romrelease.check_shipped(name, data, args.rom)
            # The stamp of the run that made the package: its commit, its builds and its release programs.
            named = package_commit((folder / "program/version.txt").read_text())
            game = game or game_pair(named or commit or need_clean(version()), repo, release=True)
            built, _, release = (repo / path for path in release_paths(name))
            if hashlib.sha256(data).digest() != hashlib.sha256(release.read_bytes()).digest():
                raise Stop(f"{name} is not the release program {release} of the stamped build")
            try:
                romrelease.only_tables(built.read_bytes(), data, args.rom)
            except (Stop, romrelease.romtables.Stop) as error:
                raise Stop(f"{name}: {error}") from None
            done = (searched or {}).get(name)
            if done and done.get("search") is not None and hashlib.sha256(data).hexdigest() == done["sha256"]:
                times[name] = done["search"]
                continue
            times[name] = romrelease.search(folder / name, args.rom, args.extracted, repo / release_paths(name)[1],
                                            args.out / "romtables" if args.out.is_dir() else None, game=game)
    return times


def check_gpu(data, repo=None):
    """These bytes of conker-gpu.dll are the library that build-windows.sh built and tested last for the RT64 patches of
    this checkout. Its stamp names the build key and the SHA-256. Ninja does not know the patches, because each set of
    patches has a source folder of its own, and a link map or a file time does not show an older library either."""
    repo = repo or REPO
    run = subprocess.run([repo / "port/rt64/build-windows.sh", "--folder"], stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, text=True)
    if run.returncode:
        raise Stop(f"port/rt64/build-windows.sh --folder failed:\n{run.stdout[-600:]}")
    folder = Path(run.stdout.rstrip("\n"))
    stamp = folder / "conker-gpu.stamp"
    wanted = [folder.name.removeprefix("windows-"), hashlib.sha256(data).hexdigest()]
    if not stamp.is_file() or stamp.read_text().split() != wanted:
        raise Stop(f"conker-gpu.dll is not the library of {stamp}, the last build with the RT64 patches of this checkout. "
                   "Run port/rt64/build.sh, port/rt64/build-windows.sh and maps.sh, and then this script again "
                   "(port/README.md)")


def check_fresh(repo=REPO):
    """Run the build tool for each program that this script does not build. It has nothing to do if the program is newer
    than all its sources.

    A dry run is not enough: the game builds check their lists of files in a step of their own.
    """
    library = repo / "port/build/rt64/conker-gpu.dll"
    check_gpu(library.read_bytes() if library.is_file() else b"", repo)
    gpu = library.resolve().parent
    builds = {"conker-gpu": gpu, "presenter": "port/build/front/windows", "sloprano64": "port/build/launcher-windows"}
    for program, folder in builds.items():
        run = subprocess.run([repo / "port/toolchain/windows/run.sh", "nice", "ninja", "-j6", "-C",
                              repo / folder, program],
                             cwd=repo, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if run.returncode or "ninja: no work to do." not in run.stdout:
            raise Stop(f"{program} was older than its sources, or has no build. Run its build script, maps.sh and "
                       "tables.py, and then this script again (port/docs/packaging.md):\n" + run.stdout[-600:])


def version_text(settings, commit):
    """program/version.txt. A release names no commit: the public tag vVERSION names its source, and the commit of the
    build can be one that a player cannot find."""
    if settings["release"]:
        return f"Sloprano 64 {settings['version']} for Windows\n"
    return f"Sloprano 64 {settings['version']} for Windows, test package, commit {commit}\n"


def is_release(text):
    """What the launcher takes from version.txt (paths::release in port/launcher/paths/paths.cpp): a release does not
    record ordinary play by default."""
    line = text.split("\n")[0]
    return line.startswith("Sloprano 64 ") and "test package" not in line


def check_version(name, text, settings):
    if is_release(text) != settings["release"]:
        raise Stop(f"{name}: the launcher does not read it as a {'release' if settings['release'] else 'test package'}")
    if settings["release"] and not re.fullmatch(rf"Sloprano 64 {re.escape(settings['version'])} for (Windows|Linux)\n", text):
        raise Stop(f"{name}: a release holds only the name, the version {settings['version']} and the system, no commit")


def package_commit(text):
    """The commit that version_text wrote into program/version.txt of a test package, or None for a release."""
    found = re.fullmatch(r"Sloprano 64 \d+\.\d+\.\d+ for Windows(?:, test package, commit (\S+))?\r?\n", text)
    if not found:
        raise Stop("program/version.txt of the package is not a text that windows.py writes")
    return found[1]


COPYRIGHT = re.compile(r"^Copyright \(c\) (\d{4}) (.+)$", re.M)


def license_holder(text):
    """The holder of the repository LICENSE, from its one copyright line."""
    found = COPYRIGHT.findall(text)
    if len(found) != 1:
        raise Stop(f"LICENSE has {len(found)} lines 'Copyright (c) YEAR HOLDER', not one")
    return found[0][1]


def license_text(text, holder):
    """The repository LICENSE with the holder of release.ini. It must have exactly one copyright line."""
    license_holder(text)
    return COPYRIGHT.sub(lambda m: f"Copyright (c) {m[1]} {holder}", text)


def notice_text(text, release):
    """NOTICE.txt. A release leaves out the line that says that it is a private test version."""
    lines = text.split("\n")
    if lines.count(TEST_LINE) != 1:
        raise Stop(f"NOTICE.txt must hold this line once: {TEST_LINE}")
    return "\n".join(line for line in lines if line != TEST_LINE or not release)


def make(folder, files, commit, settings):
    for name, source in files.items():
        if source == "version:":
            data = version_text(settings, commit).encode()
        elif source == "license:":
            data = license_text((REPO / "LICENSE").read_text(encoding="utf-8"), settings["holder"]).encode()
        else:
            path = REPO / source
            if not path.is_file():
                raise Stop(f"{name}: missing {path}")
            data = path.read_bytes()
            if name == "licenses/NOTICE.txt":
                data = notice_text(data.decode("utf-8"), settings["release"]).encode()
        if name.endswith(("README.txt", "NOTICE.txt")):
            data = data.replace(b"\n", b"\r\n")  # old editors
        target = folder / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)


def check_names(folder, files):
    found = {p.relative_to(folder).as_posix() for p in folder.rglob("*") if p.is_symlink() or not p.is_dir()}
    if found != set(files):
        raise Stop("".join(f"\n  missing: {n}" for n in sorted(set(files) - found)) +
                   "".join(f"\n  not in the list: {n}" for n in sorted(found - set(files))))


def machine_patterns(folders, user):
    """(what, pattern) for the folders of this machine and the user name."""
    out = []
    for folder in folders:
        parts = [re.escape(part) for part in Path(folder).parts[1:]]
        if parts:
            # A cross build writes \home\name as well as /home/name, and a string literal doubles the backslash.
            text = r"(?:/|\\{1,2})" + r"(?:/|\\{1,2})".join(parts)
            out.append((str(folder), re.compile(text.encode(), re.I)))
    if user not in ("", "root"):
        # Only as a folder: an author in a license can have the same first name.
        out.append((f"a folder {user}", re.compile(rb"[/\\]%b[/\\]" % re.escape(user).encode(), re.I)))
    return out


def check_machine(name, data, patterns):
    # A UTF-16 text without its zero bytes is the same text in UTF-8. Little-endian puts the zero byte second, and
    # big-endian first: each is read on its own, so a text at the end of a file counts as well.
    wide = [run[0::2] for run in re.findall(rb"(?:[\x20-\x7e]\0){4,}", data)] + \
        [run[1::2] for run in re.findall(rb"(?:\0[\x20-\x7e]){4,}", data)]
    for what, pattern in patterns:
        for kind, text in (("", data), (" as UTF-16", b"\n".join(wide))):
            hit = pattern.search(text)
            if hit:
                raise Stop(f"{name}: holds {what}{kind}: {text[max(0, hit.start() - 20):hit.end() + 60]!r}")


def map_of(path, program):
    """The bytes of the map at path, if maps.sh made it for the program with these bytes and it did not change since, or
    None. The caller gives the bytes that it uses itself, because another build can replace the file.
    PATH.sha256 names the SHA-256 of the program and of the map. The time of the files does not count, because the
    launcher step of the gate links the same program again. The caller searches the bytes that passed here, not the
    file again, because another run of maps.sh can replace it."""
    stamp = path.with_name(path.name + ".sha256")
    if not (path.is_file() and stamp.is_file()):
        return None
    data = path.read_bytes()
    hashes = [hashlib.sha256(content).hexdigest() for content in (program, data)]
    return data if stamp.read_text().split() == hashes else None


def sdl_libm(folder, files, repo=REPO):
    """{program: [names of SDL's libm objects in its link map]} of each native program of the list. The map must be the
    one of the program in the package folder, not only of the program in the build folder. A game program of
    the package is compared with its build in check_release."""
    ours = [name for name, source in files.items() if name.endswith((".exe", ".dll")) and source.startswith("port/")]
    for name in ours:
        if Path(name).name not in MAPS:
            raise Stop(f"{name}: windows.py knows no link map of it (MAPS)")
    out = {}
    for name in ours:
        program = Path(name).name
        # A release program is written minutes after the link: its map belongs to the built program.
        path = repo / MAPS[program]
        if name in RELEASE:
            built = repo / release_paths(name)[0]
            # The link writes the map of conker.exe just before the program: a few seconds count as the same link.
            if not path.is_file() or (built.exists() and path.stat().st_mtime < built.stat().st_mtime - 5):
                raise Stop(f"{path} is missing or older than {program}. Build {program} again (port/docs/packaging.md)")
            data = path.read_bytes()
        else:
            data = map_of(path, (folder / name).read_bytes())
            if data is None:
                raise Stop(f"{path} is missing or is not the map of this {program}. Run port/package/maps.sh "
                           "(port/docs/packaging.md)")
        out[program] = sorted(set(SDL_LIBM.findall(data.decode(errors="replace"))))
    return out


def notice_lines(text):
    """The words of a license comment, without the stars and the frame of a C comment."""
    return " ".join(re.sub(r"^[\s/*=]+|[\s*/=]+$", "", line) for line in text.splitlines()).split()


def source_notice(text):
    """The words of the Sun notice of an SDL libm source: the first comment frame of ==== lines that names Sun."""
    frames = re.findall(r"^[\s/*]*={4,}\s*$(.*?)^[\s/*]*={4,}\s*$", text, re.M | re.S)
    return next((notice_lines(frame) for frame in frames if "Sun Microsystems" in frame), [])


def check_sun(folder, files, repo=REPO):
    """licenses/SDL2-libm-Sun.txt is in the list exactly when a program holds SDL's libm. Then the package's copy of it
    holds the whole notice of each of those source files of the pinned SDL."""
    used = {program: objects for program, objects in sdl_libm(folder, files, repo).items() if objects}
    if bool(used) != (SUN in files):
        raise Stop(f"programs with SDL's libm: {sorted(used) or 'none'}, so the list must " +
                   ("name " if used else "not name ") + SUN)
    if used:
        packaged = notice_lines((folder / SUN).read_text(encoding="utf-8", errors="replace"))
        for objects in used.values():
            for name in objects:
                source = repo / SDL / f"src/libm/{name}.c"
                notice = source_notice(source.read_text(errors="replace")) if source.is_file() else []
                if not notice:
                    raise Stop(f"{source} is missing or has no notice of Sun Microsystems between ==== lines")
                if not any(packaged[i:i + len(notice)] == notice for i in range(len(packaged))):
                    raise Stop(f"{SUN} of the package does not hold the whole notice of {source}")
        print(f"SDL's libm in {', '.join(f'{p} ({len(o)} objects)' for p, o in sorted(used.items()))}: {SUN}")
    return used


def check_game_data(folder, files, index, known, release=False):
    romequal.one_file_each(name for name in files if name.endswith(PROGRAMS))
    used = set()
    for name in files:
        data = (folder / name).read_bytes()
        if not name.endswith(PROGRAMS):
            problems = gamedatacheck.check_text(name, data) + gamedatacheck.copies(name, data, index, {})
            if problems:
                raise Stop("game data:\n  " + "\n  ".join(problems))
            continue
        used |= romequal.check_program(name, data, index, known, release)
    romequal.check_all_used(known, used)


def holder_patterns(settings, repo=REPO):
    """The holder of the repository LICENSE, a GitHub account, which a package must not name when release.ini gives
    another one. This includes the address of the public repository: no text of a package needs it."""
    holder = license_holder((repo / "LICENSE").read_text(encoding="utf-8"))
    if holder.casefold() in settings["holder"].casefold():
        return []
    return [(f"the holder of the repository LICENSE ({holder})", re.compile(re.escape(holder).encode(), re.I))]


def check_licenses(folder, files, settings):
    """licenses/Sloprano64.txt names the holder of release.ini, NOTICE.txt has the test line only in a test, and the
    launcher reads the same kind of package from version.txt."""
    for name, source in files.items():
        text = (folder / name).read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")
        if source == "license:" and license_holder(text) != settings["holder"]:
            raise Stop(f"{name} does not name the holder of release.ini, {settings['holder']}")
        if source == "version:":
            check_version(name, text, settings)
        if name == "licenses/NOTICE.txt" and (TEST_LINE in text.split("\n")) == settings["release"]:
            raise Stop(f"{name}: a {'release' if settings['release'] else 'test package'} must "
                       f"{'not ' if settings['release'] else ''}hold the line: {TEST_LINE}")


# The programs of the package that a player sees: each opens a window, a message window or a file dialog, so each holds
# the program icon as resource group 1 (port/front/window_icon.h). conker.exe opens no window. The single .exe holds it
# too (check_exe).
ICON_PROGRAMS = ("program/sloprano64.exe", "program/conker-play.exe", "program/presenter.exe")


def check_icon(name, data):
    """The icon group 1 of a program is the project's .ico (port/package/icon/README.md). port/package/iconcheck.py does
    the same with llvm-readobj in the builds."""
    try:
        if single_exe.program_icon(data) == single_exe.icon():
            return
        reason = f"it is not {single_exe.ICON.name}"
    except (ValueError, struct.error) as error:
        reason = str(error)
    raise Stop(f"{name}: icon group 1 of the program icon: {reason}")


def check_link_time(name, data):
    """A Windows program holds no link time, in its COFF header or its debug directory. With one, two builds of a commit
    differ. The toolchain file and single_exe.py give lld --no-insert-timestamp."""
    try:
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        count, link, optional = struct.unpack_from("<2xHI8xH", data, pe + 4)
        if data[pe:pe + 4] != b"PE\0\0" or struct.unpack_from("<H", data, pe + 24)[0] != 0x20B:
            raise ValueError("no PE32+ header")
        times = [link]
        table, size = 0, 0
        if struct.unpack_from("<I", data, pe + 24 + 108)[0] > 6:
            table, size = struct.unpack_from("<II", data, pe + 24 + 112 + 8 * 6)  # the debug directory
        if size % 28:
            raise ValueError(f"a debug directory of {size} bytes, not whole entries of 28")
        if size:
            sections = [struct.unpack_from("<8xIIII", data, pe + 24 + optional + 40 * i) for i in range(count)]
            at = next((offset + table - address for _, address, length, offset in sections
                       if address <= table and table + size <= address + length), len(data))
            if at + size > len(data):
                raise ValueError("the debug directory is not inside a section and the file")
            times += [struct.unpack_from("<I", data, at + 28 * i + 4)[0] for i in range(size // 28)]
    except (ValueError, struct.error) as error:
        raise Stop(f"{name}: not a Windows program: {error}") from None
    if any(times):
        raise Stop(f"{name}: holds a link time ({', '.join(map(hex, times))}). Link it with --no-insert-timestamp "
                   "(port/toolchain/windows/x86_64-w64-mingw32.cmake)")


def check(folder, files, args, settings, index=None, searched=None, commit=None):
    check_no_python(files)
    check_names(folder, files)
    for name in ICON_PROGRAMS:
        if name in files:  # windows-files.tsv names all three
            check_icon(name, (folder / name).read_bytes())
    for name in files:
        if name.endswith(PROGRAMS):
            check_link_time(name, (folder / name).read_bytes())
    check_licenses(folder, files, settings)
    for name in files:
        if Path(name).name == "conker-gpu.dll":
            check_gpu((folder / name).read_bytes())
    check_sun(folder, files)
    patterns = machine_patterns_here() + holder_patterns(settings)
    for name in files:
        check_machine(name, (folder / name).read_bytes(), patterns)
    print(f"{len(files)} files, no Python, the names, the licenses and the paths are correct; "
          f"{', '.join(Path(n).name for n in ICON_PROGRAMS if n in files)} hold the program icon")
    for name, seconds in check_release(folder, files, args, searched=searched, commit=commit).items():
        print(f"{name}: a release program; the release search finds no run outside the allow list ({seconds:.0f} s)")
    index = index or romequal.release_index(args.rom, args.extracted)
    check_game_data(folder, files, index, read_tables(release=settings["release"]), settings["release"])
    print("no other game data found" + (", and only rows for a release" if settings["release"] else ""))
    return index


def exe_name(settings, commit):
    if settings["release"]:
        return f"{NAME}-{settings['version']}.exe"
    return f"{NAME}-{settings['version']}-test.{commit}.exe"


def check_exe(program, folder, files, index, settings):
    """The .exe holds exactly the files of the checked folder, and the SHA-256 that its start program checks. The start
    program's own bytes (the payload set to zero) hold no path of this machine and no game data."""
    data = program.read_bytes()
    if "S64_TEST_PAUSE_MS".encode("utf-16-le") in data:
        raise Stop(f"{program.name} is a build of the starter tests (S64_TEST_PAUSE), not a package")
    payload = single_exe.read_resource(data)
    digest = hashlib.sha256(payload).hexdigest()
    if digest.encode("utf-16-le") not in data:
        raise Stop(f"{program.name} does not hold the SHA-256 of its payload, {digest}")
    found = single_exe.read_payload(payload)
    wanted = single_exe.package_files(folder, files)
    if found != wanted:
        raise Stop(f"{program.name}: the payload is not the files of {folder}: "
                   f"{sorted({n for n, _ in found} ^ {n for n, _ in wanted}) or 'the bytes differ'}")
    check_icon(program.name, data)
    check_link_time(program.name, data)
    own = single_exe.without_payload(data, payload)
    check_machine(program.name, own, machine_patterns_here() + holder_patterns(settings))
    romequal.check_program(program.name, own, index, set())  # no row names the start program
    print(f"{program.name}: the payload is the {len(found)} files of the folder, SHA-256 {digest}, and it holds the "
          "program icon")
    return digest


def machine_patterns_here():
    common = subprocess.run(["git", "-C", REPO, "rev-parse", "--path-format=absolute", "--git-common-dir"], check=True,
                            capture_output=True, text=True).stdout.strip()
    return machine_patterns({Path.home(), REPO, Path(common).parent}, getpass.getuser())


def unpack_exe(program, folder):
    """Write the payload of a .exe into a folder with the names of the package (for --check)."""
    files = {}
    for name, content in single_exe.read_payload(single_exe.read_resource(program.read_bytes())):
        files[single_exe.package_name(name)] = content
        (folder / single_exe.package_name(name)).parent.mkdir(parents=True, exist_ok=True)
        (folder / single_exe.package_name(name)).write_bytes(content)
    return files


def main():
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("--rom", type=Path, required=True)
    ap.add_argument("--extracted", type=Path, required=True)
    ap.add_argument("--out", type=Path, default=REPO / "port/build/package")
    ap.add_argument("--check", type=Path, metavar="FOLDER")
    args = ap.parse_args()
    romrelease.need_sources(args.rom, args.extracted)
    files, settings = read_list(), romequal.release_settings()
    commit, full, record = version(), version(full=True), REPO / RECORD
    if settings["release"]:
        need_clean(commit)
    if args.check and args.check.suffix.lower() == ".exe":
        with tempfile.TemporaryDirectory(dir=args.out if args.out.is_dir() else None) as work:
            unpack_exe(args.check, Path(work))
            if settings["release"]:
                romrelease.check_package(record, full, Path(work), [args.check])
            index = check(Path(work), files, args, settings, commit=commit)
            check_exe(args.check, Path(work), files, index, settings)
        return
    if args.check:
        if settings["release"]:
            beside = args.check.resolve().parent / exe_name(settings, commit)
            romrelease.check_package(record, full, args.check, [beside] if beside.is_file() else [])
        check(args.check, files, args, settings, commit=commit)
        return
    check_no_python(files)
    record.unlink(missing_ok=True)  # a stopped run leaves no record
    build_release()
    check_fresh()
    folder, program = args.out / NAME, args.out / exe_name(settings, commit)
    # This script made the folder, so it can delete it. An .exe of the same name is out of date as well.
    if folder.exists():
        if not (folder / "program/version.txt").is_file():
            raise Stop(f"{folder} exists and is not a package. Delete it or choose another --out.")
        shutil.rmtree(folder)
    program.unlink(missing_ok=True)
    game_pair(commit, write=True)
    made = make_release(files, args, commit=commit)
    try:
        check_play(args)
        game_pair(commit, write=True, release=True)
    except BaseException:
        remove_release()
        raise
    for name, times in made.items():
        print(f"{name}: the ROM table tool took {times['tool']:.0f} s, the release search {times['search']:.0f} s")
    make(folder, files, commit, settings)
    index = check(folder, files, args, settings, searched=made, commit=commit)
    # A new folder of this run: the container of the compiler sees the repository, so it is under --out.
    with tempfile.TemporaryDirectory(prefix="exe-build-", dir=args.out) as work:
        single_exe.build(single_exe.package_files(folder, files), settings["version"], program, Path(work),
                         run=[REPO / "port/toolchain/windows/run.sh"])
    check_exe(program, folder, files, index, settings)
    if settings["release"] and version(full=True) != full:
        program.unlink()
        raise Stop(f"the tree changed during the run (it was {full}), so the release can hold other files than its commit")
    romrelease.write_package(record, full, folder, [program])
    for path in [folder / name for name in files if name.endswith(".exe") or name.endswith("gpu.dll")] + [program]:
        print(hashlib.sha256(path.read_bytes()).hexdigest(), path.stat().st_size, path.relative_to(args.out))


if __name__ == "__main__":
    try:
        main()
    except Stop as error:
        sys.exit(f"STOP: {error}")
