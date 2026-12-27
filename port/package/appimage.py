#!/usr/bin/env python3
"""Make the Linux AppImage from the finished release builds..

    port/package/appimage.py --rom ROM --extracted DIR [--out DIR] [--test-rows FILE]
    port/package/appimage.py --rom ROM --extracted DIR --check APPDIR [--test-rows FILE]
    port/package/appimage.py --check-source APPIMAGE

Run it on the host, after these builds (each writes a MANIFEST.txt that this script reads):

    port/package/release/build.sh     the game programs, RT64 and the presenter
    port/package/linux/launcher.sh    the native launcher sloprano64, for glibc 2.35
    port/package/linux/runtime.sh     the AppImage runtime, from source, without Zstandard

appimage-files.tsv names each file of the AppImage and its source. An AppImage is its runtime, followed by a squashfs
image of the files. The script makes it with mksquashfs, in the image of port/package/linux/Containerfile.appimage and
without network. It does not use appimagetool, whose mksquashfs writes only Zstandard: the runtime of this package does
not read that. The output, in port/build/package:

    Sloprano64.AppDir                                       the files of the AppImage
    Sloprano64-VERSION[-test.COMMIT]-x86_64.AppImage        the AppImage
    Sloprano64-VERSION[-test.COMMIT]-runtime-source.tar     the source of its runtime (libfuse: LGPL 2.1, NOTICE.txt)
    romtables/*.search.log                                  the logs of the release search

The source archive goes beside each AppImage. It holds only the sources and the build steps of the
runtime. --check-source reads these two files and linux/runtime-source. It stops if the archive is missing, if it lacks
one of the sources or holds another file, if a build file or a source differs from linux/runtime-source, or if it
belongs to another runtime or to other versions than those in the AppImage. The packing ends with it too.

The script writes only into a new folder in --out, and moves the results to these names if all checks pass. A stopped
run leaves no AppImage of its name. It leaves the logs of the search and the AppDir of the run before. A killed run
also leaves its new folder, appimage-part-*, which you can delete. The script deletes an old AppDir file by file: it
stops if that folder holds a file that appimage-files.tsv does not name. It also stops if an input stands at the path
of an output. It keeps the locks of the three builds, so none of them can change a program during the run.

A release names no commit. So the script writes the full commit and the SHA-256 of each file of the AppDir, of the
AppImage and of the source archive into port/build/release (RECORD) at the end. --check takes a release only if the tree
has no changes and this record names its commit and the same files. If the AppImage or the source archive stands beside
the AppDir, it must be the recorded one too.

With --check it tests an AppDir of this commit and writes only the logs. --out cannot be in that AppDir. In the
repository, --out must be a folder that git ignores, for example one in port/build. The checks are those of the Windows
package (windows.py). The script stops if:
- a program, the map of the variable search or the runtime differs from its MANIFEST.txt, or one of its build inputs
  changed after that build,
- a program in the AppDir is not the one that the MANIFEST.txt of its build names for its row of the list,
- another file of the AppDir differs from its source, or a license text of the runtime from the one in its archive,
- the list names a file of Python, a file of the list is missing, or the AppDir holds a file that is not in the list,
- a file has the wrong mode: AppRun and the ELF files are executable, the others are not,
- an ELF file needs a library or a symbol version that Ubuntu 22.04 or Debian 12 lacks (release/symcheck.py),
- desktop-file-validate refuses the desktop file, it lacks a key, its icon is not in the AppDir, or a hicolor icon has
  another size than its folder,
- a file holds a path of this machine, a folder with the name of its user, or the holder of the repository LICENSE
  when release.ini names another one,
- NOTICE.txt does not name each license file, or the AppImage lacks the license of a part that an ELF file holds
  (PART_LICENSES), or it has the license of such a part that no ELF file holds,
- a game program is not a release program (ADR 0025), does not load as the loader loads it, differs from its built
  program outside the map, or the release search of romtables.py finds a run or a string in it (romrelease.py),
- a file or the runtime holds game data (romequal.release_index, the search of windows.py),
- the AppImage is not the runtime of the build, followed by the squashfs image.

The Linux package has no list of accepted runs: the build removes the runs from the programs. --test-rows FILE
names a list in the form of known-tables.tsv for a local test package only, for example while a program of an older
build still holds such a run. A release refuses it.
"""
import argparse
import configparser
import contextlib
import copy
import fcntl
import getpass
import hashlib
import io
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
sys.path[:0] = [str(HERE.parent / "tools"), str(HERE / "release"), str(HERE)]
import gamedatacheck  # noqa: E402
import romequal  # noqa: E402
from romequal import Stop  # noqa: E402
import romrelease  # noqa: E402
import symcheck  # noqa: E402
import windows  # noqa: E402

NAME = "Sloprano64"
FILES = HERE / "appimage-files.tsv"
RELEASE = REPO / "port/build/release"
RECORD = "package-files.txt"  # in RELEASE: the record of the last AppImage made here (romrelease.write_package)
RUNTIME = "runtime-x86_64"
RUNTIME_SOURCE = HERE / "linux/runtime-source"
# The game programs of the AppImage (ADR 0025): {path in the AppImage: the program under port/build/release}. The build
# keeps the program before the ROM table tool as PROGRAM-built, and gives the variable pass the strict conker.
GAME = {"usr/lib/sloprano64/conker": "strict/conker", "usr/lib/sloprano64/conker-play": "rt64/game/conker-play"}
VARIABLES = ("strict/conker-built", "strict/conker.map")
SEARCH_LOGS = "romtables"  # the folder in --out with the logs of the release search

# The builds under port/build/release: {folder: what changes make its programs old}. The first pattern that matches a
# changed path decides; a path that none matches is an input. So a new kind of file counts as an input at first.
NOT_INPUTS = (r"(?:port/tests/|port/docs/|docs/|port/package/|port/portedits_max\.txt$|THIRD_PARTY\.md$|LICENSE$|"
              r"(?:.*/)?README\.md$)")
BUILDS = {
    "": ((r"port/package/release/(?:Containerfile|build\.sh|.*\.patch)$", True), (r"port/package/rom\w+\.py$", True),
         (r"port/package/icon/", True), (NOT_INPUTS + r"|port/launcher/", False)),
    "launcher/": ((r"port/launcher/(?:.*/)?(?:tests/|README\.md$)", False), (r"port/(?:launcher|front)/", True),
                  (r"port/package/icon/", True),
                  (r"port/package/linux/(?:launcher\.sh|Containerfile\.launcher)$", True),
                  (r"port/package/release/(?:Containerfile|.*\.patch)$", True), (r"", False)),
    "runtime/": ((r"port/package/linux/(?:runtime\.sh$|runtime-source/)", True), (r"", False)),
}

# The source archive of the runtime: the files of RUNTIME_SOURCE, the SHA-256 of the runtime, and one upstream archive
# of each part, with the text that the part writes into the runtime, with its version.
BUILD_FILES = {"README.txt", "Containerfile", "build.sh", "extracted-folder.patch", "SHA256SUMS"}
SOURCE_FILES = BUILD_FILES | {"RUNTIME-SHA256"}
SOURCE_VERSIONS = {"type2-runtime": "{}-without-zstd", "fuse": "{}", "squashfuse": "squashfuse {}"}

LICENSES = "usr/share/licenses/sloprano64/"
NOTICE = LICENSES + "NOTICE.txt"
# The license texts of the runtime's parts: {file of LICENSES: (part of SOURCE_VERSIONS, file in its archive)}.
RUNTIME_LICENSES = {"libfuse.txt": ("fuse", "LGPL2.txt"), "squashfuse.txt": ("squashfuse", "LICENSE"),
                    "appimage-runtime.txt": ("type2-runtime", "LICENSE")}
# License files of parts that a program holds only if it links them: the file, and a pattern of the symbols that the
# part defines. A file is in the list exactly when an ELF file defines such a symbol.
PART_LICENSES = {LICENSES + name: re.compile(pattern) for name, pattern in {
    "SDL2-libm-Sun.txt": r"^(?:SDL_uclibc_|__ieee754_|__kernel_)",  # SDL's src/libm, the math functions of Sun
    "SDL2-edid-parse.txt": r"^decode_edid$",  # SDL's src/video/x11/edid-parse.c
    "SDL2-imKStoUCS.txt": r"^keysym_to_unicode_",  # SDL's src/events/imKStoUCS.c
    # The code that wayland-scanner makes from SDL's wayland-protocols folder.
    "SDL2-wayland-protocols.txt": r"^(?:wl|wp|xdg|zxdg|zwp)_\w+_interface$",
    "pipewire.txt": r"^PIPEWIRE_",  # SDL's PipeWire driver, with the inline functions of PipeWire's headers
    "miniz.txt": r"^(?:mz_|tinfl_|tdefl_)",
    "stb.txt": r"^(?:stbi_|stbi__|stbiw__)",
    "zstd.txt": r"^ZSTD_",
}.items()}
ELF = b"\x7fELF"
BINARY = (".png",)
DESKTOP_KEYS = ("Type", "Name", "Exec", "Icon", "Categories")


def read_list(path=FILES):
    """{path in the AppImage: source}"""
    rows = [line.split("\t") for line in path.read_text().splitlines() if line and not line.startswith("#")]
    if any(len(row) != 2 for row in rows):
        raise Stop(f"{path}: each row is PATH<TAB>SOURCE")
    files = dict(rows)
    if len(files) != len(rows):
        raise Stop(f"{path} names a file twice")
    return files


def version_text(settings, commit):
    """version.txt. A release names no commit (windows.version_text)."""
    if settings["release"]:
        return f"Sloprano 64 {settings['version']} for Linux\n"
    return f"Sloprano 64 {settings['version']} for Linux, test package, commit {commit}\n"


def base_name(settings, commit):
    return f"{NAME}-{settings['version']}" + ("" if settings["release"] else f"-test.{commit}")


def git(*args, repo=REPO):
    return subprocess.run(["git", "-C", str(repo), *args], check=True, capture_output=True, text=True).stdout


def read_manifest(path):
    """(commit, {path beside the manifest: SHA-256}) of the MANIFEST.txt of a build."""
    if not path.is_file():
        raise Stop(f"{path} is missing: the build was not run, or it failed (the docstring of appimage.py names the "
                   "builds)")
    commit, hashes = None, {}
    for line in path.read_text().splitlines():
        fields = line.split()
        if fields[:1] == ["commit"]:
            if len(fields) != 2:
                raise Stop(f"{path}: the programs were built from a tree with changes: {line}")
            commit = fields[1]
        elif len(fields) >= 3 and re.fullmatch(r"[0-9a-f]{64}", fields[0]):
            if fields[2] in hashes:
                raise Stop(f"{path} names {fields[2]} twice")
            hashes[fields[2]] = fields[0]
    if not commit or not hashes:
        raise Stop(f"{path} has no commit line or no programs")
    return commit, hashes


def build_inputs(build, paths):
    """The paths of a change that are inputs of a build of BUILDS."""
    return [p for p in paths if next((is_input for pattern, is_input in BUILDS[build] if re.match(pattern, p)), True)]


def programs_of(files, release, repo):
    """{path in the AppImage: (build of BUILDS, program beside the MANIFEST.txt of that build)}"""
    prefix, out = release.relative_to(repo).as_posix() + "/", {}
    for name, source in files.items():
        if source.startswith(prefix):
            inside = source[len(prefix):]
            build = next((b for b in BUILDS if b and inside.startswith(b)), "")
            out[name] = build, inside[len(build):]
    return out


def check_staged(folder, files, release, repo):
    """Each program of the AppDir is the one that the MANIFEST.txt of its build names for its row of the list."""
    for name, (build, program) in programs_of(files, release, repo).items():
        manifest = release / build / "MANIFEST.txt"
        if hashlib.sha256((folder / name).read_bytes()).hexdigest() != read_manifest(manifest)[1].get(program):
            raise Stop(f"{name} is not the program {program} of {manifest}")


def check_builds(files, release=RELEASE, repo=REPO):
    """Each program of the list, and the runtime, is the one of the last build that made it, and no input of that build
    changed after it."""
    wanted = {build: set() for build in BUILDS}
    for build, program in programs_of(files, release, repo).values():
        wanted[build].add(program)
    if set(GAME.values()) <= wanted[""]:
        wanted[""] |= {f"{program}-built" for program in GAME.values()} | set(VARIABLES)
    others = git("ls-files", "--others", "--exclude-standard", repo=repo).split()
    for build, programs in wanted.items():
        if not programs and build != "runtime/":
            continue
        commit, hashes = read_manifest(release / build / "MANIFEST.txt")
        if build == "runtime/":
            programs = {RUNTIME, *hashes}  # the runtime and each file of its source archive
        for program in sorted(programs):
            path = release / build / program
            if program not in hashes or not path.is_file() or \
                    hashlib.sha256(path.read_bytes()).hexdigest() != hashes[program]:
                raise Stop(f"{path} is missing or is not the program of {release / build / 'MANIFEST.txt'}")
        inputs = build_inputs(build, git("diff", "--name-only", commit, "--", repo=repo).split() + others)
        if inputs:
            raise Stop(f"{', '.join(sorted(programs))}: built at {commit[:9]}, and these build inputs changed since: "
                       f"{inputs[:8]}. Run the build again.")


@contextlib.contextmanager
def locked(paths, what, kind):
    """Hold a lock on each file or folder, or stop if another process has it."""
    held = []
    try:
        for path in paths:
            held.append(os.open(path, os.O_RDONLY))
            try:
                fcntl.flock(held[-1], kind | fcntl.LOCK_NB)
            except BlockingIOError:
                raise Stop(f"{what} ({path} is locked). Try again when it is finished.") from None
        yield
    finally:
        for number in held:
            os.close(number)


def content(name, source, commit, settings, repo=REPO):
    """The bytes of a file of the AppDir, from its source."""
    if source == "version:":
        return version_text(settings, commit).encode()
    if source == "license:":
        return windows.license_text((repo / "LICENSE").read_text(encoding="utf-8"), settings["holder"]).encode()
    path = repo / source
    if not path.is_file():
        raise Stop(f"{name}: missing {path}")
    data = path.read_bytes()
    if name == NOTICE:
        return windows.notice_text(data.decode("utf-8"), settings["release"]).encode()
    return data


def make(folder, files, commit, settings, repo=REPO):
    for name, source in files.items():
        target = folder / name
        target.parent.mkdir(parents=True, exist_ok=True)
        if source.startswith("link:"):
            target.symlink_to(source[len("link:"):])
            continue
        data = content(name, source, commit, settings, repo)
        target.write_bytes(data)
        target.chmod(0o755 if executable(name, data) else 0o644)
    for path in folders_of(folder):  # mkdir takes the umask of the caller, and the modes go into the AppImage
        path.chmod(0o755)


def folders_of(folder):
    return [folder, *(p for p in sorted(folder.rglob("*")) if p.is_dir() and not p.is_symlink())]


def check_contents(folder, files, commit, settings):
    """Each file of the AppDir holds the bytes of its source."""
    for name, source in files.items():
        if not source.startswith("link:") and (folder / name).read_bytes() != content(name, source, commit, settings):
            raise Stop(f"{name} differs from its source {source}")


def check_runtime_licenses(folder, sources):
    """The license texts of the runtime's parts are those in the source archives of the runtime."""
    for name, (part, text) in RUNTIME_LICENSES.items():
        archives = [p for p in sources.iterdir() if re.fullmatch(rf"{part}-[\d.]+\.tar\.\w+", p.name)]
        if len(archives) != 1:
            raise Stop(f"{sources} must hold one archive of {part}")
        with tarfile.open(archives[0]) as tar:
            wanted = tar.extractfile(f"{archives[0].name.split('.tar.')[0]}/{text}").read()
        if not wanted or (folder / LICENSES / name).read_bytes() != wanted:
            raise Stop(f"{LICENSES}{name} is not the file {text} of {archives[0].name}")


def executable(name, data):
    return name == "AppRun" or data[:4] == ELF


def check_names(folder, files):
    found = {p.relative_to(folder).as_posix() for p in folder.rglob("*") if p.is_symlink() or not p.is_dir()}
    if found != set(files):
        raise Stop("".join(f"\n  missing: {n}" for n in sorted(set(files) - found)) +
                   "".join(f"\n  not in the list: {n}" for n in sorted(found - set(files))))
    for name, source in files.items():
        path = folder / name
        if source.startswith("link:") != path.is_symlink():
            raise Stop(f"{name}: must {'' if source.startswith('link:') else 'not '}be a link")
        if source.startswith("link:"):
            if os.readlink(path) != source[len("link:"):] or not path.resolve().is_relative_to(folder.resolve()):
                raise Stop(f"{name}: links to {os.readlink(path)}, not to {source[len('link:'):]}")
            continue
        mode = path.stat().st_mode & 0o777
        want = 0o755 if executable(name, path.read_bytes()[:4]) else 0o644
        if mode != want:
            raise Stop(f"{name}: mode {mode:o}, must be {want:o}")
    for path in folders_of(folder):
        if path.stat().st_mode & 0o7777 != 0o755:
            raise Stop(f"{path}: mode {path.stat().st_mode & 0o7777:o}, must be 755")


def check_no_python(folder, files):
    """No file of Python by its name or its source, and no script but AppRun, which needs only /bin/sh."""
    windows.check_no_python(files)
    for name, source in files.items():
        if source.startswith("link:"):
            continue
        with open(folder / name, "rb") as file:
            first = file.readline(200)
        if first.startswith(b"#!") and (name, first) != ("AppRun", b"#!/bin/sh\n"):
            raise Stop(f"{name} is a script ({first!r}): the AppImage holds only programs and AppRun")


def elves(folder, files):
    """The names of the ELF files of the AppDir, by their first bytes."""
    return sorted(n for n, s in files.items() if not s.startswith("link:") and (folder / n).read_bytes()[:4] == ELF)


def sections(data):
    """{name: (type, address, file offset, size, link, entry size)} of a 64-bit ELF file."""
    shoff, = struct.unpack_from("<Q", data, 0x28)
    shnum, shstrndx = struct.unpack_from("<HH", data, 0x3C)
    rows = [struct.unpack_from("<IIQQQQIIQQ", data, shoff + i * 64) for i in range(shnum)]
    names = rows[shstrndx][4]
    out = {}
    for name, kind, _, address, offset, size, link, _, _, entsize in rows:
        end = data.index(b"\0", names + name)
        out.setdefault(data[names + name:end].decode(), (kind, address, offset, size, link, entsize))
    return out


def symbols(data):
    """The names that an ELF file defines, from its symbol tables (.symtab and .dynsym)."""
    found, shoff = sections(data), struct.unpack_from("<Q", data, 0x28)[0]
    out = set()
    for table in (".symtab", ".dynsym"):
        if table not in found:
            continue
        _, _, offset, size, link, entsize = found[table]
        strings = struct.unpack_from("<IIQQQQIIQQ", data, shoff + link * 64)[4]  # the offset of the linked table
        for at in range(offset + entsize, offset + size, entsize):
            name, _, _, shndx, _, _ = struct.unpack_from("<IBBHQQ", data, at)
            if name and shndx:
                out.add(data[strings + name:data.index(b"\0", strings + name)].decode(errors="replace"))
    return out


def check_parts(folder, files):
    """Each license file of PART_LICENSES is in the list exactly when an ELF file holds the part.
    {license file: [ELF files that hold the part]}"""
    held = {}
    for name in elves(folder, files):
        data = (folder / name).read_bytes()
        if ".symtab" not in sections(data):
            raise Stop(f"{name} has no symbol table (it is stripped), so its parts and their licenses are unknown")
        names = symbols(data)
        for license_file, pattern in PART_LICENSES.items():
            if any(map(pattern.match, names)):
                held.setdefault(license_file, []).append(name)
    for license_file in PART_LICENSES:
        if bool(held.get(license_file)) != (license_file in files):
            raise Stop(f"ELF files with the part of {Path(license_file).name}: {held.get(license_file) or 'none'}, "
                       "so the list must " + ("name " if held.get(license_file) else "not name ") + license_file)
    return held


def png_size(data):
    """(width, height) of a PNG file, from its IHDR chunk."""
    if data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR":
        return None
    return struct.unpack_from(">II", data, 16)


def check_desktop(folder, files):
    desktops = sorted(p.name for p in folder.glob("*.desktop"))
    if len(desktops) != 1:
        raise Stop(f"the AppDir needs one .desktop file at its top, not {desktops}")
    parser = configparser.ConfigParser(interpolation=None)
    parser.optionxform = str
    parser.read(folder / desktops[0], encoding="utf-8")
    if not parser.has_section("Desktop Entry"):
        raise Stop(f"{desktops[0]} has no [Desktop Entry]")
    entry = parser["Desktop Entry"]
    missing = [key for key in DESKTOP_KEYS if not entry.get(key)]
    if missing or entry["Type"] != "Application":
        raise Stop(f"{desktops[0]}: missing {missing} or Type is not Application")
    icon = f"{entry['Icon']}.png"
    if not (folder / icon).is_file() or not (folder / ".DirIcon").is_file():
        raise Stop(f"the icon {icon} or .DirIcon is missing")
    for name in files:
        if name.startswith("usr/share/icons/"):
            found = re.fullmatch(rf"usr/share/icons/hicolor/(\d+)x\1/apps/{re.escape(icon)}", name)
            size = png_size((folder / name).read_bytes())
            if not found or size != (int(found[1]), int(found[1])):
                raise Stop(f"{name}: not a file hicolor/NxN/apps/{icon} with a picture of N x N pixels ({size})")


def check_licenses(folder, files, settings):
    for name, source in files.items():
        if source == "license:":
            text = (folder / name).read_text(encoding="utf-8")
            if windows.license_holder(text) != settings["holder"]:
                raise Stop(f"{name} does not name the holder of release.ini, {settings['holder']}")
    if NOTICE not in files:
        raise Stop(f"the list has no {NOTICE}")
    lines = (folder / NOTICE).read_text(encoding="utf-8").split("\n")
    if (windows.TEST_LINE in lines) == settings["release"]:
        raise Stop(f"{NOTICE}: a {'release' if settings['release'] else 'test package'} must "
                   f"{'not ' if settings['release'] else ''}hold the line: {windows.TEST_LINE}")
    for name in (name for name, source in files.items() if source == "version:"):
        windows.check_version(name, (folder / name).read_text(encoding="utf-8"), settings)
    # Each license text that NOTICE.txt names is in the package, and each one in the package is named.
    named = set(re.findall(r"\b([\w.+-]+\.(?:txt|md))\b", "\n".join(lines))) - {"NOTICE.txt"}
    present = {n[len(LICENSES):] for n in files if n.startswith(LICENSES)} - {"NOTICE.txt"}
    if named != present:
        raise Stop(f"NOTICE.txt names {sorted(named - present)} that the package lacks, and the package holds "
                   f"{sorted(present - named)} that NOTICE.txt does not name")


def check_symbols(folder, files):
    paths = [str(folder / name) for name in elves(folder, files)]
    if symcheck.check(paths, symcheck.read_table()):
        raise Stop("an ELF file needs a library or a symbol version that a target system lacks (above)")


def machine_patterns(settings, repo=REPO):
    common = git("rev-parse", "--path-format=absolute", "--git-common-dir", repo=repo).strip()
    return windows.machine_patterns({Path.home(), repo, Path(common).parent}, getpass.getuser()) + \
        windows.holder_patterns(settings, repo)


def check_game_programs(folder, args, release=RELEASE):
    """Each game program is a release program that loads, equals its built program outside the map, and passes the
    release search: the checks of windows.check_release."""
    pair = tuple(release / name for name in VARIABLES)
    for name, program in GAME.items():
        data = (folder / name).read_bytes()
        romrelease.check_shipped(name, data, args.rom)
        try:
            romrelease.only_tables((release / f"{program}-built").read_bytes(), data, args.rom)
        except (Stop, romrelease.romtables.Stop) as error:
            raise Stop(f"{name}: {error}") from None
        romrelease.search(folder / name, args.rom, args.extracted, logs=args.out / SEARCH_LOGS, game=pair)


def check_game_data(folder, files, runtime, index, known):
    """No file holds a run of game bytes. Text files get every test of gamedatacheck.py. The ELF files, the icons and
    the runtime are searched as raw bytes. known: the runs of --test-rows."""
    programs, used = {RUNTIME: runtime}, set()
    for name, source in sorted(files.items()):
        if source.startswith("link:"):
            continue
        data = (folder / name).read_bytes()
        if data[:4] == ELF:
            programs[name] = data
        elif name.endswith(BINARY):
            romequal.check_program(name, data, index, set())  # no list names a picture
        else:
            problems = gamedatacheck.check_text(name, data) + gamedatacheck.copies(name, data, index, {})
            if problems:
                raise Stop("game data:\n  " + "\n  ".join(problems))
    romequal.one_file_each(programs)
    for name, data in programs.items():
        used |= romequal.check_program(name, data, index, known)
    romequal.check_all_used(known, used)


def check(folder, files, args, settings, runtime, commit):
    """commit: the version of the tree before the packing, because a new file in --out can change the tree."""
    check_names(folder, files)
    check_staged(folder, files, RELEASE, REPO)
    check_contents(folder, files, commit, settings)
    check_runtime_licenses(folder, RELEASE / "runtime/sources")
    check_no_python(folder, files)
    check_desktop(folder, files)
    check_licenses(folder, files, settings)
    parts = check_parts(folder, files)
    patterns = machine_patterns(settings)
    for name, source in files.items():
        if not source.startswith("link:"):
            windows.check_machine(name, (folder / name).read_bytes(), patterns)
    windows.check_machine(RUNTIME, runtime, patterns)
    check_symbols(folder, files)
    print(f"{len(files)} files, no Python; the names, modes, desktop file, icons, licenses, paths and symbol versions "
          "are correct; parts: " + ", ".join(f"{Path(k).stem} in {len(v)}" for k, v in sorted(parts.items())))
    check_game_programs(folder, args)
    known = romequal.read_tables(args.test_rows) if args.test_rows else set()
    check_game_data(folder, files, runtime, romequal.release_index(args.rom, args.extracted), known)
    print("no game data found" + (f", except the {len(known)} test rows of {args.test_rows}" if known else ""))


def join(runtime, squashfs):
    """An AppImage. The runtime looks for the squashfs image at its own end: the end of its table of sections, which
    must be the end of the file."""
    shoff, = struct.unpack_from("<Q", runtime, 0x28)
    shentsize, shnum = struct.unpack_from("<HH", runtime, 0x3A)
    if runtime[:4] != ELF or runtime[8:11] != b"AI\x02" or shoff + shentsize * shnum != len(runtime):
        raise Stop("the runtime is not an ELF file with the mark of an AppImage of type 2 that ends with its sections")
    if squashfs[:4] != b"hsqs" or struct.unpack_from("<H", squashfs, 20)[0] != 1:
        raise Stop("the squashfs image is not one that is packed with gzip")
    return runtime + squashfs


def set_times(folder, when):
    for path in sorted(folder.rglob("*"), reverse=True) + [folder]:
        os.utime(path, (when, when), follow_symlinks=False)


def source_archive(sources, out, when):
    """A tar file with the sources of the runtime, with fixed times and owners. runtime.sh built the runtime from
    exactly these files."""
    top = out.name.removesuffix(".tar")
    with tarfile.open(out, "w", format=tarfile.USTAR_FORMAT) as tar:
        for path in sorted(sources.iterdir()):
            info = tarfile.TarInfo(f"{top}/{path.name}")
            data = path.read_bytes()
            info.size, info.mtime, info.mode = len(data), when, 0o644
            tar.addfile(info, io.BytesIO(data))


def check_source(appimage):
    """The source archive beside an AppImage is there, is enough to build the runtime again, and is that of the runtime
    in the AppImage. The build files must be those of RUNTIME_SOURCE, whose SHA256SUMS names the upstream archives."""
    archive = appimage.with_name(appimage.name.removesuffix("-x86_64.AppImage") + "-runtime-source.tar")
    if not appimage.is_file() or not archive.is_file():
        raise Stop(f"{appimage} or its source archive {archive.name} is missing: both go to the player "
                   "(libfuse, LGPL 2.1)")
    with open(appimage, "rb") as file:
        header = file.read(64)
        if header[:4] != ELF:
            raise Stop(f"{appimage} does not start with a runtime")
        shoff, (shentsize, shnum) = struct.unpack_from("<Q", header, 0x28)[0], struct.unpack_from("<HH", header, 0x3A)
        file.seek(0)
        runtime = file.read(shoff + shentsize * shnum)
    top, found = archive.name.removesuffix(".tar") + "/", {}
    with tarfile.open(archive) as tar:
        for member in tar:
            name = member.name.removeprefix(top)
            if not member.isfile() or not member.name.startswith(top) or name in found:
                raise Stop(f"{archive.name} holds {member.name} twice, or it is not a file of the runtime source")
            found[name] = tar.extractfile(member).read()
    sums = dict(line.split()[::-1] for line in found.get("SHA256SUMS", b"").decode().splitlines())
    if set(found) != SOURCE_FILES | set(sums) or len(sums) != len(SOURCE_VERSIONS):
        raise Stop(f"{archive.name} holds {sorted(found)}, and must hold {sorted(SOURCE_FILES)} and "
                   f"{len(SOURCE_VERSIONS)} source archives")
    parts = {name: re.fullmatch(r"([\w-]+?)-([\d.]+)\.tar\.\w+", name) for name in sums}
    if sorted(match and match[1] for match in parts.values()) != sorted(SOURCE_VERSIONS):
        raise Stop(f"{archive.name} must hold one source archive of each of {sorted(SOURCE_VERSIONS)}, and it holds "
                   f"{sorted(sums)}")
    for name, digest in sums.items():
        part, version = parts[name].groups()
        if hashlib.sha256(found[name]).hexdigest() != digest:
            raise Stop(f"{archive.name}: {name} is not the file that SHA256SUMS names")
        if SOURCE_VERSIONS[part].format(version).encode() + b"\0" not in runtime:
            raise Stop(f"{archive.name} holds {part} {version}, and the runtime in {appimage.name} holds "
                       "another version")
    for name in sorted(BUILD_FILES):
        if found[name] != (RUNTIME_SOURCE / name).read_bytes():
            raise Stop(f"{archive.name}: {name} is not the file of {RUNTIME_SOURCE}, so the archive can fail to build "
                       "the runtime")
    if found["RUNTIME-SHA256"].split()[:1] != [hashlib.sha256(runtime).hexdigest().encode()]:
        raise Stop(f"{archive.name} is the source of another runtime than the one in {appimage.name}")
    print(f"{archive.name}: the source of the runtime in {appimage.name} ({', '.join(sorted(sums))})")


def tool_image():
    """The image of linux/Containerfile.appimage on the release image. It is built once, with the network."""
    recipe = HERE / "linux/Containerfile.appimage"
    base = b"".join((HERE / "release" / name).read_bytes() for name in ("Containerfile", "sdl2-no-xvnc.patch"))
    release = "conker-release:" + hashlib.sha256(base).hexdigest()[:16]  # the tag of release/build.sh
    if subprocess.run(["podman", "image", "exists", release]).returncode:
        raise Stop(f"the release image {release} is missing. Run port/package/release/build.sh first.")
    image = "conker-appimage:" + hashlib.sha256(base + recipe.read_bytes()).hexdigest()[:16]
    if subprocess.run(["podman", "image", "exists", image]).returncode:
        subprocess.run(["podman", "build", "-q", "--security-opt", "label=disable", "--pull=never", "--build-arg",
                        f"BASE=localhost/{release}", "-t", image, "-f", recipe, recipe.parent], check=True,
                       stdout=subprocess.DEVNULL)
    return image


def pack(folder, out, runtime):
    """Check the desktop file and pack the AppDir in the tool image, without network. mksquashfs takes the times from
    the files (set_times), makes root the owner of all files, and writes the time of the commit into the image, so the
    same files give the same AppImage."""
    image, part = tool_image(), out.with_suffix(".squashfs")
    part.unlink(missing_ok=True)
    when = str(int(folder.stat().st_mtime))
    script = ("desktop-file-validate /in/*.desktop && exec mksquashfs /in \"/out/$1\" -comp gzip -b 1M -noappend "
              "-all-root -no-xattrs -no-progress -mkfs-time \"$2\"")
    run = subprocess.run(["podman", "run", "--rm", "--init", "--pull=never", "--network", "none", "--security-opt",
                          "label=disable", "--userns=keep-id", "-v", f"{folder}:/in:ro", "-v", f"{out.parent}:/out",
                          image, "sh", "-c", script, "sh", part.name, when],
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if run.returncode or not part.is_file():
        raise Stop(f"the packing failed with status {run.returncode}:\n{run.stdout[-2000:]}")
    out.write_bytes(join(runtime, part.read_bytes()))
    out.chmod(0o755)
    part.unlink()


def check_place(out):
    """In the repository, --out must be a folder that git ignores as a whole: then no rule can bring back a file in it.
    The next run would take a file that git sees for a changed input of the builds."""
    if not out.is_relative_to(REPO):
        return
    new = [path for path in (out, *out.parents) if not path.exists()]
    out.mkdir(parents=True, exist_ok=True)  # git knows only of an existing folder if a rule for folders matches it
    seen = subprocess.run(["git", "-C", str(REPO), "check-ignore", "-q", str(out)]).returncode
    for path in new:
        path.rmdir()
    if seen:
        raise Stop(f"--out {out} is in the repository, and git does not ignore this folder. Its files would count as "
                   "changes. Choose a folder in port/build or one outside the repository.")
    logs = out / SEARCH_LOGS
    if logs.is_symlink():
        raise Stop(f"{logs} is a link, so the logs can go into a folder that git sees. Delete the link or choose another "
                   "--out.")


def check_outputs(folder, outputs, files, inputs):
    """Nothing that this run deletes or replaces is an input or a file that the script did not make. folder: the AppDir
    that this run replaces, or None."""
    for path in inputs:
        for output in ([folder] if folder else []) + outputs:
            if romrelease.same(path, output) or output.resolve() in path.resolve().parents or \
                    path.resolve() in output.resolve().parents:
                raise Stop(f"{path} is an input, and the output {output} is at the same path, in it or around it. "
                           "Choose another --out. Nothing was deleted.")
    if folder is None:
        return
    if folder.is_symlink() or folder.exists() and not folder.is_dir():
        raise Stop(f"{folder} is not a folder. Delete it or choose another --out.")
    other = [p for p in folder.rglob("*") if (p.is_symlink() or not p.is_dir())
             and p.relative_to(folder).as_posix() not in files]
    if other:
        raise Stop(f"{folder} holds files that are not of the AppImage: {[str(p) for p in other[:8]]}. Move them, or "
                   "delete the folder yourself. Nothing was deleted.")


def remove_appdir(folder, files):
    """Delete the files that the list names, and then the empty folders. So a file that came into the folder after
    check_outputs stays, and stops the script."""
    if not folder.is_dir():
        return
    for name in files:
        (folder / name).unlink(missing_ok=True)
    for path in sorted((p for p in folder.rglob("*") if p.is_dir()), reverse=True):
        path.rmdir()
    folder.rmdir()


def main():
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("--rom", type=Path)
    ap.add_argument("--extracted", type=Path)
    ap.add_argument("--out", type=Path, default=REPO / "port/build/package")
    ap.add_argument("--check", type=Path, metavar="APPDIR")
    ap.add_argument("--test-rows", type=Path, metavar="FILE")
    ap.add_argument("--check-source", type=Path, metavar="APPIMAGE")
    args = ap.parse_args()
    if args.check_source:
        check_source(args.check_source)
        return
    if not args.rom or not args.extracted:
        ap.error("--rom and --extracted are missing")
    args.out = args.out.resolve()
    check_place(args.out)
    romrelease.need_sources(args.rom, args.extracted)
    files, settings = read_list(), romequal.release_settings()
    if settings["release"] and args.test_rows:
        raise Stop("release.ini says release = true: a release takes no --test-rows")
    locks = [p for p in (RELEASE / build / "build.lock" for build in BUILDS) if p.is_file()]
    with locked(locks, "a build runs, and it can change a program of the package", fcntl.LOCK_SH):
        check_builds(files)
        package(files, args, settings)


def package(files, args, settings):
    """Make the AppDir, the AppImage and the source archive, or only check an AppDir (--check). All output goes into a
    new folder first, also the logs of the release search."""
    runtime, commit = (RELEASE / "runtime" / RUNTIME).read_bytes(), windows.version()
    full, record = windows.version(full=True), RELEASE / RECORD
    if settings["release"]:
        windows.need_clean(commit)
    folder, base = args.out / f"{NAME}.AppDir", base_name(settings, commit)
    out, source = args.out / f"{base}-x86_64.AppImage", args.out / f"{base}-runtime-source.tar"
    logs = [args.out / SEARCH_LOGS / f"{Path(name).name}.search.log" for name in GAME]  # the names of romrelease.py
    outputs = logs if args.check else [out, source, *logs]
    inputs = [path for path in (args.rom, args.extracted, args.test_rows, args.check, RELEASE) if path]
    check_outputs(None if args.check else folder, outputs, files, inputs)
    args.out.mkdir(parents=True, exist_ok=True)
    with locked([args.out], "another run of this script uses the same --out", fcntl.LOCK_EX):
        # A stopped run leaves no AppImage and no log that looks like its own.
        for path in outputs + ([] if args.check else [record]):
            path.unlink(missing_ok=True)
        work = Path(tempfile.mkdtemp(prefix="appimage-part-", dir=args.out))
        inside = copy.copy(args)
        inside.out = work
        try:
            if args.check:
                if settings["release"]:
                    beside = [args.check.resolve().parent / path.name for path in (out, source)]
                    romrelease.check_package(record, full, args.check, [path for path in beside if path.is_file()])
                check(args.check, files, inside, settings, runtime, commit)
                return
            made = work / folder.name
            make(made, files, commit, settings)
            check(made, files, inside, settings, runtime, commit)
            when = int(git("log", "-1", "--format=%ct").strip())
            set_times(made, when)
            pack(made, work / out.name, runtime)
            source_archive(RELEASE / "runtime/sources", work / source.name, when)
            check_source(work / out.name)
            if settings["release"] and windows.version(full=True) != full:
                raise Stop(f"the tree changed during the run (it was {full}), so the release can hold other files than "
                           "its commit")
            remove_appdir(folder, files)
            made.rename(folder)
            (work / source.name).rename(source)
            (work / out.name).rename(out)  # after its source archive, so it never stands there without it
            romrelease.write_package(record, full, folder, [out, source])
        finally:
            for log in logs:  # also after a stop, because they tell the reason
                if (work / SEARCH_LOGS / log.name).is_file():
                    log.parent.mkdir(exist_ok=True)
                    (work / SEARCH_LOGS / log.name).rename(log)
            shutil.rmtree(work)  # the new folder of this run
    for path in out, source:
        print(hashlib.sha256(path.read_bytes()).hexdigest(), path.stat().st_size, path.name)


if __name__ == "__main__":
    try:
        main()
    except Stop as error:
        sys.exit(f"STOP: {error}")
