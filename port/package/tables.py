#!/usr/bin/env python3
"""Name the variable and the source file of each copied run in the Windows programs, for known-tables.tsv.

    port/package/tables.py --rom ROM --extracted DIR [--out FILE]

windows.py finds runs of bytes in the programs that equal bytes of the game's ROM or of its unpacked files. This tool
finds each run in the link map of the program. It stops if a run does not lie in the data of a source file that git
tracks, or if the run comes from an asset. Read the new list before you commit it, because windows.py accepts exactly
its rows. The game programs are the release programs that windows.py makes (ADR 0025), with the maps of their builds.
The maps of the other programs come from port/package/maps.sh, so run that first. The tool stops if such a map or its
program does not have the SHA-256 that maps.sh recorded.

Each row keeps the mark of the same run (SHA-1 and length) in the same program in port/package/known-tables.tsv:
"owner" or "test". A program that newly holds a run of an owner row gets a row of its own, marked "test". A new row is
"test". Only a maintainer marks a row "owner" or adds one (romequal.py, allowcheck.py). The tool stops if the list is
missing or empty (a list without rows needs its first line, romequal.HEADER), or if the new list would drop an owner
row (its run is in no program any more): only a maintainer removes such a row.

An owner row names one file, with its places and the proof that the file is built without ROM input.
The tool keeps both as the list has them: a run that moved stops the release check until a maintainer updates its row.
A row of a file that this tool does not search stays as it is.

The tool uses the release search of the packages, which also finds a run that starts inside another run
(romequal.release_index).

The new list goes to FILE, by default known-tables.tsv itself. The tool writes it to a temporary file beside FILE and
renames that file to FILE only after the whole list is ready, so a stop leaves FILE as it was. Do not redirect the
output into the list: the shell empties the list before the tool reads its marks.
"""
import argparse
import bisect
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

import romequal
import windows

PROGRAMS = {"conker.exe": windows.release_paths("program/conker.exe")[2],
            "conker-play.exe": windows.release_paths("program/conker-play.exe")[2],
            "conker-gpu.dll": "port/build/rt64/conker-gpu.dll",
            "presenter.exe": "port/build/front/windows/presenter.exe",
            "sloprano64.exe": "port/build/launcher-windows/play/sloprano64.exe"}


def map_text(program, content):
    """The link map of the program with these bytes. A map of maps.sh must be the one of these bytes
    (windows.map_of), because the map of another build names other variables. A game program writes its own
    map in its build."""
    file = windows.REPO / windows.MAPS[program]
    if program in {Path(name).name for name in windows.RELEASE}:
        return file.read_text()
    data = windows.map_of(file, content)
    if data is None:
        raise windows.Stop(f"{file} is missing or is not the map of this {program}. Run port/package/maps.sh "
                           "(port/docs/packaging.md)")
    return data.decode()


def read_map(path):
    """([(address, size, object file, section)], [(address, symbol)]) of a link map, both in address order."""
    return parse_map(path.read_text())


def parse_map(text):
    chunks, symbols = [], []
    for line in text.splitlines():
        fields = line.split(None, 3)
        if len(fields) < 4 or not re.fullmatch("[0-9a-f]{8}", fields[0]):
            continue
        address, size, name = int(fields[0], 16), int(fields[1], 16), fields[3]
        member = re.fullmatch(r"(.*):\((.*)\)", name)
        if member:
            chunks.append((address, size, member[1], member[2]))
        elif fields[2] == "0":
            symbols.append((address, name))
    return sorted(chunks), sorted(symbols)


def sections(data):
    """(file offset, size in the file, address) of each section of a PE file."""
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    count, optional = struct.unpack_from("<H12xH", data, pe + 6)
    for i in range(count):
        _, _, address, size, offset = struct.unpack_from("<8sIIII", data, pe + 24 + optional + 40 * i)
        yield offset, size, address


def source_file(obj, tracked):
    """The tracked source of an object file. A library member has none."""
    path = re.sub(r"\.obj$", "", obj)
    while path:
        if path in tracked:
            return path
        path = path.partition("/")[2]
    # The port's own objects have a short name in the map.
    name = re.sub(r"\.obj$", "", obj)
    found = [t for t in tracked if t.startswith("port/src/") and t.endswith("/" + name)]
    return found[0] if len(found) == 1 else None


def library_object(obj):
    """The short name of an object of RT64, SDL, ImGui or another library."""
    return "library: " + re.sub(r"^.*/(?=[^/]+$)", "", obj)


def attribute(data, run, where, chunks, symbols):
    """(object, section, [symbols]) of the bytes of a run. Zero bytes at its ends can be padding or a neighbor."""
    start = where + len(run) - len(run.lstrip(b"\0"))
    end = where + len(run.rstrip(b"\0"))
    offset, _, address = next(s for s in sections(data) if s[0] <= start < s[0] + s[1])
    first, last = start - offset + address, end - offset + address
    owners = [c for c in chunks if c[0] < last and c[0] + c[1] > first and c[1]]
    if not owners:
        return [(first, last - first, "tables that the linker makes", "")], []  # for example the exports of a DLL
    places = [a for a, _ in symbols]
    names = [n for a, n in symbols[max(0, bisect.bisect_right(places, first) - 1):bisect.bisect_left(places, last)]]
    low = min(c[0] for c in owners)
    names = [n for a, n in symbols if n in names and low <= a < last]
    return owners, list(dict.fromkeys(names))


def kind(run, section):
    text = run.strip(b"\0")
    printable = sum(0x20 <= b < 0x7F or b in (0, 9, 10) for b in text)
    if section.startswith(".text"):
        return "code"
    return "string" if printable == len(text) and any(b > 0x40 for b in text) else "table"


def main():
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("--rom", type=Path, required=True)
    ap.add_argument("--extracted", type=Path, required=True)
    ap.add_argument("--out", type=Path, default=romequal.TABLES)
    args = ap.parse_args()
    marks = romequal.marks(romequal.TABLES)
    fields = romequal.owner_fields(romequal.TABLES)
    # The rows of other files stay: this tool searches only the native programs (windows.MAPS).
    others = [row for row in romequal.read_rows(romequal.TABLES) if not set(row[5].split(",")) & set(windows.MAPS)]
    index = romequal.release_index(args.rom, args.extracted)
    tracked = set(subprocess.run(["git", "-C", windows.REPO, "ls-files"], check=True, capture_output=True,
                                 text=True).stdout.splitlines())
    rows, named = {}, set()
    for program, path in PROGRAMS.items():
        path = (windows.REPO / path).resolve()
        data = path.read_bytes()
        chunks, symbols = parse_map(map_text(program, data))
        for where, run, source, at in windows.copied_runs(data, index):
            owners, names = attribute(data, run, where, chunks, symbols)
            files = list(dict.fromkeys(source_file(obj, tracked) or library_object(obj) for _, _, obj, _ in owners))
            library = program in ("conker-gpu.dll", "presenter.exe", "sloprano64.exe")
            ours = all(f.startswith(("conker/src/", "port/src/")) for f in files)
            if source.startswith("rzip/") or not (library or ours):
                sys.exit(f"{program}: {len(run)} bytes of {source} at {at:#x} are in {files} {names}")
            # A row per run and per variable and source: two programs whose maps name other variables get two rows.
            # A program names a run by its first place in the program.
            if (windows.short(run), len(run), program) in named:
                continue
            named.add((windows.short(run), len(run), program))
            key = (windows.short(run), len(run), kind(run, owners[0][3]), ",".join(names) or "(no name)",
                   ",".join(files))
            rows.setdefault(key, []).append(program)
    lines = [romequal.HEADER,
             "# SHA-1 (first 12 digits), bytes, kind, variable, C source, programs, mark (owner: allowed in a release "
             "by the owner,",
             "# test: in test packages only). An owner row names one file, then its places and the proof that the file "
             "is built",
             "# without ROM input. Only the owner extends this list (port/package/allowcheck.py)."]
    kept = set()
    for (sha, size, what, names, files), programs in sorted(rows.items(),
                                                           key=lambda r: (r[0][4], r[0][3], r[0][:2], r[0][2])):
        programs = list(dict.fromkeys(programs))
        for p in programs:
            if marks.get((sha, size, p)) == "owner":
                lines.append("\t".join([sha, str(size), what, names, files, p, "owner", *fields[(sha, size, p)]]))
                kept.add((sha, size, p))
        these = [p for p in programs if marks.get((sha, size, p), "test") == "test"]
        if these:
            lines.append("\t".join([sha, str(size), what, names, files, ",".join(these), "test"]))
    lines += ["\t".join(row) for row in others]
    kept |= {(row[0], int(row[1]), p) for row in others for p in row[5].split(",")}
    dropped = sorted(k for k, mark in marks.items() if mark == "owner" and k not in kept)
    if dropped:
        raise windows.Stop("the new list drops these runs of owner rows (SHA-1, bytes, program), and only a maintainer "
                           f"removes them: {dropped}")
    write_list(args.out, "\n".join(lines) + "\n")


def write_list(path, text):
    """Write the list to a temporary file beside path, then rename it: a stop leaves path as it was."""
    path = path.resolve()
    handle, temp = tempfile.mkstemp(prefix=f".{path.name}.", dir=path.parent)
    try:
        # mkstemp makes the file 0600. The list keeps the mode of the old one, else 0644 as git checks it out.
        os.fchmod(handle, path.stat().st_mode & 0o7777 if path.exists() else 0o644)
        with os.fdopen(handle, "w", encoding="utf-8", newline="\n") as out:
            out.write(text)
        os.replace(temp, path)
    except BaseException:
        Path(temp).unlink(missing_ok=True)
        raise
    print(f"tables.py: wrote {path}", file=sys.stderr)


if __name__ == "__main__":
    try:
        main()
    except windows.Stop as error:
        sys.exit(str(error))
