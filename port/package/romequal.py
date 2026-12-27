"""The search for ROM-equal runs in the programs of a package, and the allow list known-tables.tsv.

The package scripts (windows.py, and later the AppImage) call this module on every program that they ship. It is the one place of this search: tables.py and the ROM table tool use it too.

A program holds a copy of game bytes when a run of its bytes equals bytes of one of these sources:
- the ROM,
- the unpacked files of `make extract`,
- the game's code and data segments with 2-byte and 4-byte words in this machine's byte order.
The index hashes windows of `window` bytes at a stride of `window` bytes, so it finds each run of 2 * window - 1
bytes or more (63 bytes with the default of 32). With overlaps (ProgramIndex) it also finds a run that overlaps an
earlier one: the release search of the packages and the ROM table tool use it. It cannot find shorter runs,
compressed data, compiled code, tables with another element size or a changed order, and strings under that length.
The limit: a run is found only if it holds a whole window that a source indexes, that is a window
at a multiple of `window` in that source with 4 or more different byte values. So a run whose windows at such places
all have fewer than 4 values (zero fill, a table of small flags) is not found, at any length, even with up to
window - 1 other bytes at each end.

known-tables.tsv names each accepted run: the first 12 digits of its SHA-1, its length, its kind, its variables, its
source, the programs that hold it, and its mark. The mark "owner" is a row that a maintainer approved for a release,
and "test" a row for test packages only. A release build (release.ini, release = true) accepts only "owner" rows. Only
the maintainer extends the list: allowcheck.py checks the commits that change it. The list has no rows now: the
builds leave out the library tables that equal bytes of the ROM (port/rt64/patches/10-rom-equal-tables.patch, port/front/menu_font.py).

An owner row names one file and has two more columns: the places of the run in that file (file offsets
in hexadecimal) and the proof that the file is built without ROM input. A release accepts the run only at those
places. A test package accepts the run of any row at any place.
"""
import configparser
import hashlib
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "tools"))
import gamedatacheck  # noqa: E402

US_SHA1 = "4cbadd3c4e0729dec46af64ad018050eada4f47a"
WINDOW = 32
TABLES = HERE / "known-tables.tsv"
RELEASE = HERE / "release.ini"
MARKS = ("owner", "test")
# The first line that tables.py writes. A list with this line and no rows is whole: no program holds a run.
HEADER = "# The runs of game bytes that windows.py accepts in a package. tables.py writes this list."
COLUMNS = 7  # SHA-1, bytes, kind, variable, C source, programs, mark
OWNER_COLUMNS = 9  # and, for an owner row: the places in its one file, the proof


class Stop(Exception):
    pass


def release_settings(path=RELEASE):
    """{"version", "holder", "release"} of release.ini. release is a bool."""
    parser = configparser.ConfigParser(interpolation=None)
    if not parser.read(path, encoding="utf-8") or not parser.has_section("package"):
        raise Stop(f"{path} is missing or has no [package] section")
    section = parser["package"]
    try:
        out = {"version": section["version"], "holder": section["holder"], "release": section.getboolean("release")}
    except (KeyError, ValueError) as error:
        raise Stop(f"{path}: {error}") from None
    if out["release"] is None:
        raise Stop(f"{path}: release is missing (true for a release, false for a test package)")
    if not re.fullmatch(r"\d+\.\d+\.\d+", out["version"]):
        raise Stop(f"{path}: version {out['version']!r} is not of the form 1.2.3")
    if not out["holder"].strip():
        raise Stop(f"{path}: holder is empty")
    # A release is a deliberate step: one changed word, or the line of an earlier release, does not make one.
    named = section.get("release_version")
    if out["release"] and named != out["version"]:
        raise Stop(f"{path}: release = true needs the line release_version = {out['version']} too")
    if not out["release"] and named is not None:
        raise Stop(f"{path}: release_version is only for a release (release = true)")
    return out


def swapped(data, width):
    data = data[:len(data) - len(data) % width]
    out = bytearray(data)
    for i in range(width):
        out[i::width] = data[width - 1 - i::width]
    return bytes(out)


class ProgramIndex(gamedatacheck.Index):
    """The index of the program search. It differs from the index of the repository check (gamedatacheck.Index) in
    two ways. It keeps the windows of names and paths (every_window): a program must not hold such bytes of the game
    either. Its search looks at every offset of the program, so it also finds a run that starts inside another run."""

    TRIES = 256  # the places of one window that `copies` follows in each source; more stop the search

    def __init__(self, window=WINDOW):
        super().__init__(window, window, every_window=True)

    def copies(self, data, off, known):
        """Each copy that holds data[off:off + window], at any place of any source, at its full length: (start,
        source, offset, length). known maps (source, offset in source - offset in data) to the spans that earlier
        calls found: a place inside one of them is the same copy, so it is not followed again."""
        chunk, out = data[off:off + self.window], []
        for name, src in self.sources:
            at, tries = src.find(chunk), 0
            while at >= 0 and tries < self.TRIES:
                # Keyed by name: game_index gives each source its own name.
                spans = known.setdefault((name, at - off), [])
                if not any(lo <= off and off + self.window <= hi for lo, hi in spans):
                    start, s = off, at
                    while start > 0 and s > 0 and data[start - 1] == src[s - 1]:
                        start, s = start - 1, s - 1
                    end = off + self.window
                    while end < len(data) and s + end - start < len(src) and data[end] == src[s + end - start]:
                        end += 1
                    spans.append((start, end))
                    out.append((start, name, s, end - start))
                at, tries = src.find(chunk, at + 1), tries + 1
            if at >= 0:
                raise Stop(f"the window of {self.window} bytes at offset {off:#x} of the program has more than "
                           f"{self.TRIES} places in {name}: the search follows only {self.TRIES} (ProgramIndex.TRIES)")
        return out

    def find(self, data):
        """Each copy in data that no other copy holds, by offset: (offset in data, source name, offset in source,
        length). Two copies can overlap.

        The search looks at every offset of data. If the window there equals an indexed window of any source, it
        follows that window to every place in every source (copies), up to TRIES places in each source. So it finds
        each copy that holds a window equal to an indexed window, wherever the copy starts and in whichever source
        that window is indexed. A copy of 2 * window - 1 bytes or more holds a whole window that its source indexes at
        a multiple of `window`, unless that window has fewer than 4 different byte values: the index leaves such
        windows out (gamedatacheck.Index). A copy whose windows are all such windows, and that holds no window that
        another source indexes, is not found, at any length. gamedatacheck.Index.find goes on at the end of a copy,
        so it also misses a copy that starts inside another one."""
        w, found, known = self.window, set(), {}
        for off in range(len(data) - w + 1):
            if hash(data[off:off + w]) in self.hashes:
                found.update(self.copies(data, off, known))
        order = {name: i for i, (name, _) in enumerate(self.sources)}
        out, reach = [], -1
        for hit in sorted(found, key=lambda h: (h[0], -h[3], order[h[1]], h[2])):
            if hit[0] + hit[3] > reach:  # not inside a copy that starts before it or at the same place
                out.append(hit)
                reach = hit[0] + hit[3]
        return out


def new_index(window=WINDOW, overlaps=False):
    """An empty index of the search. Unlike the repository check, it keeps the windows of names and paths. With
    overlaps, it also finds the runs that overlap an earlier one (ProgramIndex). The ROM table tool and the release
    search of the packages use it (release_index)."""
    return ProgramIndex(window) if overlaps else gamedatacheck.Index(window, window, every_window=True)


def release_index(rom, extracted):
    """The index of the package checks (windows.py, tables.py), for a test package and a release: with overlaps, so
    that a run that starts inside another run is found too. The packages ship the release programs of the ROM table
    tool (ADR 0025), so the 7 runs that only this search finds in the gated Windows conker.exe are zero there."""
    return game_index(rom, extracted, overlaps=True)


def game_index(rom, extracted, window=WINDOW, overlaps=False):
    """The sources of the search, from the US ROM and the folder of `make extract`."""
    index = new_index(window, overlaps)
    data = gamedatacheck.rom_bytes(rom)
    if hashlib.sha1(data).hexdigest() != US_SHA1:
        raise Stop(f"{rom} is not the US ROM")
    index.add("ROM", data)
    segments = sorted((extracted / "game/rzip").rglob("*.bin"))
    assets = sorted((extracted / "rzip").rglob("*.bin"))
    if not segments or not assets:
        raise Stop(f"{extracted} does not hold the unpacked files (make extract)")
    # The packed segment ends and the start-up segment is not packed: it is the first part of the ROM.
    parts = [("ROM start", data[0x1000:0x2D4B0])]
    for path in segments + assets:
        raw = path.read_bytes()
        index.add(path.relative_to(extracted).as_posix(), raw)
        if path in segments:
            parts.append((path.relative_to(extracted).as_posix(), raw))
    for name, raw in parts:
        for width in (2, 4):
            index.add(f"{name} in {width}-byte words", swapped(raw, width))
    return index


def short(run):
    return hashlib.sha1(run).hexdigest()[:12]


def copied_runs(data, index):
    """(offset, bytes, source, offset in the source) of each copied run that the search must find."""
    least = 2 * index.window - 1
    return [(at, data[at:at + size], source, where) for at, source, where, size in index.find(data) if size >= least]


def read_rows(path=TABLES):
    """The rows of the allow list: a test row has COLUMNS fields, an owner row OWNER_COLUMNS (one file, its places and
    the proof). A list without rows is good only with the first line that tables.py writes (HEADER): then no program
    held a run. A missing, empty or damaged list stops every reader, the checks of a test package
    and of a release too."""
    lines = path.read_text().splitlines() if path.is_file() else []
    rows = [line.split("\t") for line in lines if line and not line.startswith("#")]
    if not rows and lines[:1] != [HEADER]:
        raise Stop(f"{path} is missing or has no rows, so the marks are unknown. Restore it from git first")
    owners = {}
    for number, row in enumerate(rows, 1):
        if len(row) not in (COLUMNS, OWNER_COLUMNS) or row[6] not in MARKS \
                or not re.fullmatch(r"[0-9a-f]{12}", row[0]) or not re.fullmatch(r"[1-9][0-9]*", row[1], re.ASCII):
            raise Stop(f"{path}: row {number} is not SHA-1, bytes, kind, variable, source, programs, "
                       f"owner or test: {row}")
        if (row[6] == "owner") != (len(row) == OWNER_COLUMNS):
            raise Stop(f"{path}: row {number}: an owner row, and only an owner row, has the places and the proof: "
                       f"{row}")
        if row[6] == "owner" and ("," in row[5] or not row[5].strip() or not row[8].strip()
                                  or not all(re.fullmatch(r"0x[0-9a-f]+", p) for p in row[7].split(","))):
            raise Stop(f"{path}: row {number}: an owner row names one file, its places (0x1234,0x5678) and the proof "
                       f"that the file is built without ROM input: {row}")
        # The readers key an owner row by its run and file (owner_fields, tables.py), so a second row of the
        # same run in the same file would lose its places and its proof there. All places of a run in a file belong
        # in one row. The key holds the length as a number, as the readers do; a length is also written only one way
        # (no leading zero, no sign, ASCII digits), above.
        if row[6] == "owner":
            first = owners.setdefault((row[0], int(row[1]), row[5]), number)
            if first != number:
                raise Stop(f"{path}: row {number}: a second owner row of the run {row[0]} of {row[1]} bytes in "
                           f"{row[5]} (the first is row {first}). Put all places of the run in that file in one row")
    return rows


def places(row):
    """The places of an owner row, as numbers."""
    return [int(p, 16) for p in row[7].split(",")]


def read_tables(path=TABLES, release=False):
    """The accepted runs. A test package: {(program, first digits of the SHA-1, bytes)} of every row. A release:
    {(program, first digits of the SHA-1, bytes, place)} of the owner rows, so it accepts a run only at a place of its
    row."""
    rows = read_rows(path)
    if release:
        return {(row[5], row[0], int(row[1]), at) for row in rows if row[6] == "owner" for at in places(row)}
    return {(program, row[0], int(row[1])) for row in rows for program in row[5].split(",")}


def key(program, run, at, release):
    """The key of a run of a program in read_tables(release=release)."""
    return (program, short(run), len(run), at) if release else (program, short(run), len(run))


def owner_fields(path=TABLES):
    """{(first digits of the SHA-1, bytes, program): (places, proof)} of the owner rows, for tables.py."""
    return {(row[0], int(row[1]), row[5]): (row[7], row[8]) for row in read_rows(path) if row[6] == "owner"}


def marks(path=TABLES):
    """{(first digits of the SHA-1, bytes, program): mark} of the list, for tables.py. A mark belongs to the programs
    of its row: an owner row of one program does not accept the same run in another program. A missing or empty list
    stops (read_rows), because a new list made without it would lose the marks."""
    rows = read_rows(path)
    out = {}
    for row in rows:
        for program in row[5].split(","):
            if out.setdefault((row[0], int(row[1]), program), row[6]) != row[6]:
                raise Stop(f"{path} marks the run {row[0]} of {row[1]} bytes in {program} both owner and test")
    return out


def one_file_each(names):
    """The rows of the list name a program by its base name, and an owner row names one file. So two
    programs of a package with one base name (also in another case, as Windows reads names) would share the rows and
    the places of one file: stop."""
    seen = {}
    for name in names:
        first = seen.setdefault(Path(name).name.casefold(), name)
        if first != name:
            raise Stop(f"{first} and {name} have one base name, and the allow list names a program by its base name "
                       f"(an owner row names one file)")


def check_program(name, data, index, known, release=False):
    """The accepted rows that a program holds. Any other run stops."""
    used = set()
    program = Path(name).name
    runs = copied_runs(data, index)
    for at, run, where, offset in runs:
        row = key(program, run, at, release)
        if row not in known:
            why = ("known-tables.tsv does not list them at this place in an owner row, and this is a release "
                   "build (release.ini)") if release else "known-tables.tsv does not list them (port/package/tables.py)"
            raise Stop(f"{name}: {len(run)} bytes at {at} are bytes of {where} at {offset:#x}, and {why}")
        used.add(row)
    print(f"  {name}: {len(runs)} known runs, {sum(len(r[1]) for r in runs)} of {len(data)} bytes")
    return used


def check_all_used(known, used):
    """Each accepted row is in a program: an old row would accept a later copy without an approval."""
    if known != used:
        raise Stop(f"known-tables.tsv lists runs that no program holds: {sorted(known - used)}")
