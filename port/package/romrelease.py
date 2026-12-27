#!/usr/bin/env python3
"""Make the release program of a built game program for a package, and check the game programs of a package
(ADR 0025).

    python3 port/package/romrelease.py --rom ROM --extracted DIR --game-elf CONKER --game-map MAP BUILT OUT [--map MAP]
        [--logs DIR]
    python3 port/package/romrelease.py --rom ROM --extracted DIR --sources

BUILT is a game program built with the CMake option PORT_ROM_TABLES=ON: conker or conker-play of Linux, or conker.exe
or conker-play.exe of Windows with MAP, the lld link map of its build. CONKER is the Linux conker of the same commit,
built with the option and not stripped, and --game-map its GNU ld map: the variable pass of the tool reads the game's
variables from them, and the tool stops if the two do not fit together. The script runs the ROM table tool
(romtables.py) on it, which sets the ROM-equal runs to zero and fills the map, into OUT.part. Then it runs the release
search (romtables.py --search) on OUT.part. Only if both pass does it rename OUT.part to OUT. If the tool stops, or the
search finds a run of 31 bytes or more outside the allow list or a string that the string pass would take, the script
stops with status 1 and leaves no OUT. So a package never takes a built program, a check program or a program with such
a run or string. The script prints the time that the
tool and the search take. --logs DIR keeps their output, the tool's report, its variables report and its scan report
there (addresses, sources and hashes; no game bytes).

--sources only checks that ROM is the US ROM and that DIR holds the whole extract of `make extract`, with a message
that says what is missing. A release build needs both (ADR 0025): the tool and the search read
them. An extract with a file missing or changed gives the tool and the search the same smaller index, so both pass and
a run stays in the program. So the script compares the files of game/rzip and rzip with the extract of the US ROM
(EXTRACT: their count and a SHA-256 of their names and contents).

BUILT, OUT and OUT.part must be other files than the ROM, the maps, CONKER and the files of the extract: the script
deletes OUT and OUT.part first.

A release program must load as the loader loads it (loads(): the map, its streams and each run against the ROM, the
unused slots of the map empty, each run zero in the file). So a map that lost runs, or a run that is not zero, stops
the package.

port/package/windows.py and port/package/release/build.sh call this script. windows.py also calls check_shipped() and
search() on the game programs of its package folder: each must be a release program (its map filled, its runs set to
zero), and the release search must pass on the bytes that ship. release/build.sh gives its strict conker and conker.map
as CONKER, from the same build. windows.py builds the Linux conker in the same run, and write_stamp() and check_stamp()
make sure that it is of the package's commit. windows.py and appimage.py also record each package that they make
(write_package). A release names no commit, so their --check compares it with that record (check_package).
"""
import argparse
import hashlib
from pathlib import Path
import os
import subprocess
import sys
import time
import zlib

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import romequal  # noqa: E402
from romequal import Stop  # noqa: E402
import romtables  # noqa: E402

TOOL = HERE / "romtables.py"
KINDS = {0: "built", romtables.FILLED: "check", romtables.FILLED | romtables.ZEROED: "release"}
# The files of game/rzip and rzip that `make extract` writes from the US ROM: their count, and the SHA-256 of their
# names and contents (extract_digest). The search of the tool reads exactly these files (romequal.game_index).
EXTRACT = (3043, "cb0b7afa562a187fb0566e94187e797918e42c91b47b04940966c445f55b8abc")


def extract_digest(extracted):
    """(count, SHA-256) of the files of game/rzip and rzip under extracted: their names and the SHA-256 of each."""
    extracted = Path(extracted)
    files = sorted(p for part in ("game/rzip", "rzip") for p in (extracted / part).rglob("*.bin"))
    digest = hashlib.sha256()
    for path in files:
        digest.update(path.relative_to(extracted).as_posix().encode() + b"\0" +
                      hashlib.sha256(path.read_bytes()).digest())
    return len(files), digest.hexdigest()


def need_sources(rom, extracted):
    """Stop with a clear message if ROM is not the US ROM or DIR holds no extract."""
    why = "the release programs need the US ROM and the extract of `make extract` (ADR 0025)"
    if rom is None or not Path(rom).is_file():
        raise Stop(f"{why}: there is no ROM at {rom}. Give it with --rom")
    if hashlib.sha1(romequal.gamedatacheck.rom_bytes(rom)).hexdigest() != romequal.US_SHA1:
        raise Stop(f"{why}: {rom} is not the US ROM (SHA-1 {romequal.US_SHA1})")
    if extracted is None or not all(any((Path(extracted) / part).rglob("*.bin")) for part in ("game/rzip", "rzip")):
        raise Stop(f"{why}: {extracted} does not hold the extract (game/rzip and rzip). Run `make extract`, and "
                   "give its folder with --extracted")
    count, digest = extract_digest(extracted)
    if (count, digest) != EXTRACT:
        raise Stop(f"{why}: {extracted} is not the whole extract of the US ROM. Its game/rzip and rzip hold {count} "
                   f"files (SHA-256 {digest[:12]}), the extract holds {EXTRACT[0]} (SHA-256 {EXTRACT[1][:12]}). A file "
                   "is missing or changed. Run `make extract` again")


def state(data):
    """"built" (the map is empty), "check" (filled, the runs kept) or "release" (filled, the runs set to zero)."""
    try:
        at = romtables.find_map(data)
    except romtables.Stop:
        raise Stop("it has no map of the ROM tables, or more than one: it was built without PORT_ROM_TABLES") from None
    _, _, _, count, flags, _, _ = romtables.HEADER.unpack_from(data, at)
    kind = KINDS.get(flags)
    if kind is None or (kind == "built") != (count == 0):
        raise Stop(f"its map has {count} entries and the flags {flags:#x}, which romtables.py never writes")
    return kind


def regions(data):
    """The loaded regions of an ELF or PE program (romtables.Region), without its symbols."""
    if data[:4] == b"\x7fELF":
        return romtables.elf_regions(data)
    if data[:2] == b"MZ":
        return romtables.pe_regions(data)[0]
    raise Stop("it is not an ELF or a PE program")


def loads(data, rom, places=None, spans=None):
    """Load the map of a release program as port/src/data/romtables.c does, against the ROM, without writing: the header,
    each stream (its packed bytes in the ROM, their hash, the unpacked size), each run (its place in the file, all zero
    there, and the hash of the bytes that the loader makes from its source). The slots of the map after the last
    stream and the last run must be empty: a map that lost runs leaves their bytes zero in the program, and the
    loader would not write them. The pad bytes of the header and of each run are zero. No run lies in an executable
    section, and a run has the READONLY flag only if its section is not writable (the loader writes into any address
    it names, and opens only a READONLY run for the write). places: the loaded regions (else regions(data)). spans: a
    list that gets (file offset, length, bytes) of the map (bytes None) and of each run (the bytes that the loader
    writes there). Returns the count of runs."""
    # The ROM in big-endian order, as romtables.py reads it, so a byte-swapped .v64 or .n64 ROM works too.
    data, rom = bytes(data), romequal.gamedatacheck.rom_bytes(rom)
    at = romtables.find_map(data)
    _, version, capacity, count, flags, nstreams, home = romtables.HEADER.unpack_from(data, at)
    pad = at + romtables.HEADER.size - 12  # the 4 pad bytes before home
    if version != romtables.VERSION or flags != romtables.FILLED | romtables.ZEROED or not 0 < count <= capacity \
            or nstreams > romtables.STREAMS or any(data[pad:pad + 4]):
        raise Stop(f"its map is not the map of a release program (version {version}, flags {flags:#x}, {count} runs "
                   f"of {capacity}, {nstreams} streams)")
    places = regions(data) if places is None else places

    def region_of(address, size):
        for r in places:
            if r.address <= address and address + size <= r.address + r.hi - r.lo:
                return r
        return None
    if next((r.address_of(at) for r in places if r.lo <= at < r.hi), None) != home:
        raise Stop(f"its map says that it is at {home:#x}, which is not its link address")
    base = at + romtables.HEADER.size
    entries = base + romtables.STREAMS * romtables.STREAM.size
    end = entries + capacity * romtables.ENTRY.size
    if any(data[base + nstreams * romtables.STREAM.size:entries]) or \
            any(data[entries + count * romtables.ENTRY.size:end]):
        raise Stop(f"its map has {count} runs and {nstreams} streams, but its slots after them are not empty: the map "
                   "lost runs, and the loader would leave their bytes zero")
    if spans is not None:
        spans.append((at, end - at, None))
    streams = []
    for i in range(nstreams):
        romoff, packed, size, digest = romtables.STREAM.unpack_from(data, base + i * romtables.STREAM.size)
        raw = rom[romoff:romoff + packed]
        if not packed or len(raw) != packed or romtables.fnv(raw) != digest:
            raise Stop(f"stream {i} of its map is not in this ROM")
        unpack = zlib.decompressobj(-15)
        out = unpack.decompress(raw, size + 1)
        if len(out) != size or not unpack.eof:
            raise Stop(f"stream {i} of its map does not unpack to {size:#x} bytes")
        streams.append(out)
    used, last = set(), 0
    for i in range(count):
        address, size, off, source, width, flags, pad, digest = romtables.ENTRY.unpack_from(
            data, entries + i * romtables.ENTRY.size)
        region = region_of(address, size)
        lo = None if region is None else region.lo + address - region.address
        if not 0 < size <= romtables.MAX_RUN or width not in (1, 2, 4) or source > nstreams or lo is None \
                or lo < last or at < lo + size and lo < end or pad:
            raise Stop(f"run {i} of its map is not valid ({size:#x} bytes at {address:#x}, source {source}, width "
                       f"{width})")
        if region.prot not in ("r", "rw") or flags != (romtables.READONLY if region.prot == "r" else 0):
            raise Stop(f"run {i} of its map ({size:#x} bytes at {address:#x}) lies in {region.section} ({region.prot}) "
                       f"with the flags {flags:#x}: the tool writes runs only into data, with READONLY exactly where "
                       "the section is not writable")
        last = lo + size
        if any(data[lo:lo + size]):
            raise Stop(f"run {i} of its map ({size:#x} bytes at {address:#x}) is not zero in the program")
        raw = rom if source == 0 else streams[source - 1]
        used.add(source)
        if (off + size + width - 1) // width * width > len(raw):
            raise Stop(f"run {i} of its map is outside its source")
        made = bytes(raw[o - o % width + (width - 1 - o % width)] for o in range(off, off + size))
        if romtables.fnv(made) != digest:
            raise Stop(f"run {i} of its map ({size:#x} bytes at {address:#x}) does not equal its source in this ROM")
        if spans is not None:
            spans.append((lo, size, made))
    if used - {0} != set(range(1, nstreams + 1)):
        raise Stop("its map has a stream that no run uses")
    return count


def only_tables(built, release, rom):
    """The release program, after the loader wrote its runs, equals its built program everywhere outside the map: each
    run gets back the bytes of the built program, and no other byte differs (the spans come from the map of
    the release program itself, so a forged run must also give back the built bytes). Then a check of the built
    program's code holds for the release program too."""
    built, spans = bytes(built), []
    loads(release, rom, spans=spans)
    loaded = bytearray(release)
    if len(built) != len(loaded):
        raise Stop(f"it has {len(loaded)} bytes, and its built program {len(built)}")
    # The map must stay where the build put it. The magic of the built program comes only from the initializer of
    # port_romTablesMap (find_map refuses a second one), and the C loader reads the map there. A map moved elsewhere,
    # with home rewritten, would load in Python and excuse the bytes under it.
    at, home = romtables.find_map(bytes(release)), romtables.find_map(built)
    if at != home:
        raise Stop(f"its map is at {at:#x}, and the map of its built program at {home:#x}")
    inside = bytearray(len(loaded))
    for lo, size, made in spans:
        if made is None:
            inside[lo:lo + size] = b"\1" * size
        elif made != built[lo:lo + size]:
            raise Stop(f"the loader writes other bytes at {lo:#x} ({size:#x} bytes) than its built program holds there")
        else:
            loaded[lo:lo + size] = made
    other = next((i for i in range(len(loaded)) if built[i] != loaded[i] and not inside[i]), None)
    if other is not None:
        raise Stop(f"after loading it differs from its built program at {other:#x}, outside the map")


def check_shipped(name, data, rom=None):
    """A package ships only release programs: the output of romtables.py, not the built program or a check program.
    With the ROM, the release program must also load (loads)."""
    try:
        kind = state(data)
    except Stop as error:
        raise Stop(f"{name}: {error}") from None
    if kind != "release":
        raise Stop(f"{name} is the {kind} program, not the release program: a package ships only the output of "
                   "romtables.py without --check (ADR 0025)")
    if rom is not None:
        try:
            loads(data, rom)
        except (Stop, romtables.Stop) as error:
            raise Stop(f"{name} does not load as a release program: {error}") from None


def run(command):
    start = time.monotonic()
    done = subprocess.run([str(word) for word in command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return done.returncode, done.stdout, time.monotonic() - start


def tail(text, lines=12):
    return "\n  ".join(text.rstrip().splitlines()[-lines:])


def keep(logs, name, text):
    if logs is not None:
        Path(logs).mkdir(parents=True, exist_ok=True)
        (Path(logs) / name).write_text(text)


def game_args(game):
    """--game-elf and --game-map of the tool: game is (the Linux conker of the same commit, its GNU ld map)."""
    if game is None or len(game) != 2 or not all(game):
        raise Stop("the ROM table tool needs the Linux conker of the same commit and its GNU ld map (--game-elf and "
                   "--game-map)")
    return ["--game-elf", game[0], "--game-map", game[1]]


def stamp_text(commit, files):
    lines = [f"commit {commit}"]
    for path in map(Path, files):
        if not path.is_file():
            raise Stop(f"{path} is missing: build it again")
        lines.append(f"{hashlib.sha256(path.read_bytes()).hexdigest()} {path}")
    return "\n".join(lines) + "\n"


def write_stamp(stamp, commit, files):
    """Record that FILES (the Linux conker, its GNU ld map and the built game programs) come from the build of COMMIT
    in this run: the commit, then the SHA-256 and the path of each file."""
    Path(stamp).write_text(stamp_text(commit, files))


def check_stamp(stamp, commit, files):
    """Stop unless STAMP names COMMIT and FILES with their bytes of now: the Linux conker that gives the variables of
    a game program must come from the same commit and the same build."""
    stamp = Path(stamp)
    if not stamp.is_file():
        raise Stop(f"{stamp} is missing: the Linux conker has no record of its commit. Make the package again")
    old, new = stamp.read_text().splitlines(), stamp_text(commit, files).splitlines()
    if old[:1] != new[:1]:
        raise Stop(f"the Linux conker of the variable pass is of {old[0] if old else 'no commit'}, and the package of "
                   f"commit {commit} ({stamp}). Make the package again")
    if old != new:
        changed = sorted(set(new) - set(old))
        raise Stop(f"{stamp}: these files changed after the build of commit {commit}: "
                   f"{', '.join(line.split(' ', 1)[1] for line in changed)}. Make the package again")


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def package_text(commit, folder, finished):
    """The commit, then each file of the package folder and each finished file (the .exe, or the AppImage and its source
    archive) with its SHA-256."""
    rows = [f"commit {commit}"]
    for path in sorted(Path(folder).rglob("*")):
        if path.is_symlink() or not path.is_dir():
            what = f"link:{os.readlink(path)}" if path.is_symlink() else digest(path)
            rows.append(f"file {what} {path.relative_to(folder).as_posix()}")
    return "\n".join(rows + [f"finished {digest(path)} {Path(path).name}" for path in finished]) + "\n"


def write_package(stamp, commit, folder, finished):
    """Record the package that a run made. The record is not in the package, so two builds of a commit in two folders
    still give the same bytes. commit: the full hash, with "-changed" for a tree with changes."""
    Path(stamp).write_text(package_text(commit, folder, finished))


def check_package(stamp, commit, folder, finished):
    """Stop unless the run that wrote STAMP made this release from COMMIT: the same files in the folder with the same
    bytes, and each file of finished. The package itself names no commit."""
    stamp = Path(stamp)
    if not stamp.is_file():
        raise Stop(f"{stamp} is missing: no finished run of this folder made the release. Make the package again")
    old, new = stamp.read_text().splitlines(), package_text(commit, folder, finished).splitlines()
    if old[:1] != new[:1]:
        raise Stop(f"the last package of this folder is of {old[0] if old else 'no commit'}, and the checkout is of commit "
                   f"{commit} ({stamp}). Make the package again")
    kinds = [{line for line in lines if line.startswith("file ")} for lines in (old, new)]
    if other := sorted({line.split(" ", 2)[2] for line in kinds[0] ^ kinds[1]}):
        raise Stop(f"the release is not the package that the last run made ({stamp}). These files differ: "
                   f"{', '.join(other[:8])}")
    made = {line.split(" ", 2)[2]: line.split(" ", 2)[1] for line in old if line.startswith("finished ")}
    for path in map(Path, finished):
        if digest(path) != made.get(path.name):
            raise Stop(f"{path} is not the file that the last run made ({stamp})")


def search(program, rom, extracted, mapfile=None, logs=None, python=sys.executable, game=None):
    """The release search of romtables.py on a release program. Stops if it finds a run outside the allow list or if it
    stops. game: (the Linux conker of the same commit, its GNU ld map), for the variable pass of the search. Returns
    its time in seconds."""
    program = Path(program)
    status, output, seconds = run([python, "-B", TOOL, "--rom", rom, "--extracted", extracted, program, "--search",
                                   *game_args(game), *(["--map", mapfile] if mapfile else [])])
    keep(logs, f"{program.name}.search.log", output)
    print(f"romrelease: {program.name}: the release search took {seconds:.0f} s, status {status}", flush=True)
    if status == 1:
        raise Stop(f"{program}: the release search found runs of 31 bytes or more outside the allow list, or strings "
                   f"that the string pass would take, so it is not packaged:\n  {tail(output)}")
    if status:
        raise Stop(f"{program}: the release search stopped (status {status}):\n  {tail(output)}")
    return seconds


def make(built, out, rom, extracted, mapfile=None, logs=None, python=sys.executable, game=None):
    """Write the release program of BUILT to OUT: the tool, the loader check, then the release search. game: (the Linux
    conker of the same commit, its GNU ld map), for the variable pass. Stops on a tool stop, a found run or a program
    that does not load, and leaves no OUT then. Stops first, deleting nothing, if OUT is an input (distinct). Returns
    {"tool": seconds, "search": seconds, "sha256": of OUT}."""
    built, out = Path(built), Path(out)
    part = out.with_name(out.name + ".part")
    pair = game_args(game)
    distinct(out, part, built, rom, mapfile, extracted, game)
    out.unlink(missing_ok=True)
    part.unlink(missing_ok=True)
    try:
        kind = state(built.read_bytes())
    except Stop as error:
        raise Stop(f"{built}: {error}") from None
    if kind != "built":
        raise Stop(f"{built} is a {kind} program: the tool takes the program as the build wrote it")
    logs = None if logs is None else Path(logs)
    reports = []
    if logs is not None:
        logs.mkdir(parents=True, exist_ok=True)
        reports = ["--report", logs / f"{out.name}.tsv", "--variables-report", logs / f"{out.name}.vars.tsv",
                   "--scan-report", logs / f"{out.name}.scan.txt"]
    status, output, seconds = run([python, "-B", TOOL, "--rom", rom, "--extracted", extracted, built, "--out", part,
                                   *pair, *(["--map", mapfile] if mapfile else []), *reports])
    keep(logs, f"{out.name}.tool.log", output)
    print(f"romrelease: {out.name}: the tool took {seconds:.0f} s, status {status}", flush=True)
    times = {"tool": seconds, "search": None}
    try:
        if status:
            raise Stop(f"{built}: the ROM table tool stopped (status {status}), so it is not packaged:\n  "
                       f"{tail(output)}")
        check_shipped(str(part), part.read_bytes(), rom)
        times["search"] = search(part, rom, extracted, mapfile, logs, python, game)
    except BaseException:
        part.unlink(missing_ok=True)
        raise
    part.replace(out)
    times["sha256"] = hashlib.sha256(out.read_bytes()).hexdigest()
    print(f"romrelease: {out} sha256 {times['sha256']}", flush=True)
    return times


def same(a, b):
    """a and b name one file: the same path, or one file under two names (a hard link)."""
    a, b = Path(a), Path(b)
    if a.resolve() == b.resolve():
        return True
    try:
        return os.path.samefile(a, b)
    except OSError:
        return False


def distinct(out, part, built, rom, mapfile, extracted, game=(None, None)):
    """Stop before anything is deleted if OUT or OUT.part is an input: BUILT, the ROM, a map, the Linux conker, or in
    the extract."""
    inputs = {"the built program": built, "the ROM": rom, "the map": mapfile, "the Linux conker": game[0],
              "the GNU ld map of the Linux conker": game[1]}
    for path in out, part:
        for what, other in inputs.items():
            if other is not None and same(path, other):
                raise Stop(f"{path} is {what}: the release program must be another file, so nothing was deleted")
        if extracted is not None and Path(extracted).resolve() in Path(path).resolve().parents:
            raise Stop(f"{path} is in the extract {extracted}: the release program must be another file, so nothing "
                       "was deleted")


def main(argv=None):
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("--rom", type=Path, required=True)
    ap.add_argument("--extracted", type=Path, required=True)
    ap.add_argument("--sources", action="store_true", help="only check the ROM and the extract")
    ap.add_argument("--map", type=Path, help="the lld link map of a PE program")
    ap.add_argument("--game-elf", type=Path, help="the Linux conker of the same commit, with the option, not stripped")
    ap.add_argument("--game-map", type=Path, help="the GNU ld map of that conker (conker.map in its build folder)")
    ap.add_argument("--logs", type=Path, help="a folder for the output, the report and the scan report")
    ap.add_argument("built", type=Path, nargs="?")
    ap.add_argument("out", type=Path, nargs="?")
    args = ap.parse_args(argv)
    if args.sources == bool(args.built and args.out):
        ap.error("give either --sources or BUILT and OUT")
    if not args.sources and not (args.game_elf and args.game_map):
        ap.error("BUILT and OUT need --game-elf and --game-map: the Linux conker of the same commit and its GNU ld map")
    try:
        need_sources(args.rom, args.extracted)
        if not args.sources:
            make(args.built, args.out, args.rom, args.extracted, args.map, args.logs,
                 game=(args.game_elf, args.game_map))
    except Stop as error:
        print(f"romrelease: STOP: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
