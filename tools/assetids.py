#!/usr/bin/env python3
"""assetids.py — write conker/include/assetids.h, the enum of every asset id, from the asset lists.

    assetids.py           write the header
    assetids.py --check   fail if the committed header differs from what the lists give

An asset id is the index of a file in the texture pool: the rzip files packed back to back from
compressed_ROM_START (game/Texture/TextureLoad/textureload.c), whose stored sizes are gTextureRomSizes
(game/Level/LevelModels/levelmodels.c). config/compressed.<v>.yaml lists those files in ROM order. The
enum names every id in that order, so each value follows from the order alone, in every version.

Names: ASSET_<US id>, 4 upper-case hex digits (ASSET_0909 is US file 0x909). A file that US does not
have is named after the newest version that has it, with that version's id: ASSET_EU_08B2 is EU file
0x8B2. A descriptive name (NAMES below) replaces the neutral one only with evidence (tools/RENAMING.md,
"Asset ids").

Inputs: only the names and the order of the files, and the yaml's sizes to check the alignment of two
lists. Nothing here reads the ROM. The versions are those of conker/include/version.h, oldest first.
A version is described here only when its code is split (US and EU today); a version with no entry in
VERSION_LISTS takes the US list unchanged.

To describe another version (debug, ECTS):
1. Add an entry to VERSION_LISTS: `empty` (its empty slots, by its own ids) and `edits` (relative to the
   US list, by US id, in increasing order): ("insert", US_ID, N) for N files of its own before US file
   US_ID, ("drop", US_ID, N) for N US files from US_ID on that it does not have, and ("changed", US_ID)
   for a US file whose bytes differ in that version (same id, other sizes).
2. Run this script. It fails unless every pair of aligned files has the same compressed and
   uncompressed sizes in the two yaml lists (or is marked "changed") and the counts add up.
3. Check the values against that version's game (its gTextureRomSizes and the ids its code uses).
A file that only some versions have goes under an #if on the ordered VERSION of version.h: an
unbroken range of versions gives `VERSION >= VERSION_X`, `VERSION <= VERSION_X`, `VERSION == VERSION_X`
or both bounds; any other set gives the || of its ranges.

Plain Python with no third-party module, deterministic output.
"""
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
HEADER = REPO / "conker" / "include" / "assetids.h"

# The versions of conker/include/version.h, in its order (oldest first).
VERSIONS = ["ects", "debug", "us", "eu"]

# The empty slots of the US pool: ids whose gTextureRomSizes entry is 0 (texture_getAddress returns
# 0x80000000 for them). They have no line in the yaml lists, which list only files with data.
US_EMPTY = [0x6E7, 0x6E8]

# The other versions whose lists are described (see the docstring).
VERSION_LISTS = {
    "eu": {
        "empty": [0x6E7, 0x6E8],
        # EU's files 0x8B2 and 0x8B3 are its own: every US id from 0x8B2 on is 2 higher in EU.
        "edits": [("insert", 0x8B2, 2)],
    },
}

# Descriptive names, by neutral name: {"ASSET_0909": "ASSET_<WORDS>"}. Each needs Conker Explorer evidence
# (tools/RENAMING.md, "Asset ids"); none yet. After a change, run this script and tools/rename.py over the code.
NAMES = {}

ENTRY = re.compile(r"^- compressed: (\d+)$")
FIELD = re.compile(r"^  (start|uncompressed): (\d+)$")


def read_list(version):
    """[(compressed, uncompressed)] of config/compressed.<version>.yaml, in order."""
    path = REPO / "config" / f"compressed.{version}.yaml"
    files = []
    lines = path.read_text().splitlines()
    if not lines or lines[0] != "files:":
        sys.exit(f"{path}: does not start with 'files:'")
    for n, line in enumerate(lines[1:], 2):
        m = ENTRY.match(line)
        if m:
            files.append([int(m.group(1)), None])
            continue
        m = FIELD.match(line)
        if m and files:
            if m.group(1) == "uncompressed":
                files[-1][1] = int(m.group(2))
            continue
        sys.exit(f"{path}:{n}: unexpected line {line!r}")
    return [tuple(f) for f in files]


def with_empty(files, empty):
    """The pool of a version: its yaml files with None at the empty slots (ids in that version)."""
    pool = list(files)
    for i in sorted(empty):
        pool.insert(i, None)
    return pool


def align(version, us_pool):
    """[(us_id or None, version_id)] for the pool of `version`, checked against its yaml list."""
    spec = VERSION_LISTS[version]
    pool = with_empty(read_list(version), spec["empty"])
    pairs = []
    changed = set()
    us_id = 0
    edits = sorted(spec["edits"], key=lambda e: e[1])
    for e in edits:
        if e[0] == "changed":
            changed.add(e[1])
    for e in edits:
        if e[0] == "changed":
            continue
        kind, at, count = e
        if at < us_id:
            sys.exit(f"{version}: edit {e} overlaps the one before it")
        while us_id < at:
            pairs.append((us_id, None))
            us_id += 1
        if kind == "insert":
            pairs.extend((None, None) for _ in range(count))
        elif kind == "drop":
            us_id += count
        else:
            sys.exit(f"{version}: unknown edit {e}")
    while us_id < len(us_pool):
        pairs.append((us_id, None))
        us_id += 1
    if len(pairs) != len(pool):
        sys.exit(f"{version}: the edits give {len(pairs)} ids, the yaml and empty slots {len(pool)}")
    out = []
    for vid, (uid, _) in enumerate(pairs):
        if uid is not None:
            a, b = us_pool[uid], pool[vid]
            if (a is None) != (b is None):
                sys.exit(f"{version}: US id {uid:#x} and {version} id {vid:#x}: one is an empty slot, one is not")
            if a != b and uid not in changed:
                sys.exit(f"{version}: US id {uid:#x} {a} and {version} id {vid:#x} {b} differ in size "
                         "(mark it 'changed' only with evidence that it is the same file)")
        elif pool[vid] is None:
            sys.exit(f"{version}: its own file {vid:#x} is an empty slot")
        out.append((uid, vid))
    return out


def condition(have):
    """The #if test for the versions in `have` (None if every version has the entry)."""
    flags = [v in have for v in VERSIONS]
    if all(flags):
        return None
    ranges = []
    i = 0
    while i < len(VERSIONS):
        if flags[i]:
            j = i
            while j + 1 < len(VERSIONS) and flags[j + 1]:
                j += 1
            ranges.append((i, j))
            i = j + 1
        else:
            i += 1
    parts = []
    for lo, hi in ranges:
        lo_n, hi_n = f"VERSION_{VERSIONS[lo].upper()}", f"VERSION_{VERSIONS[hi].upper()}"
        if lo == hi:
            parts.append(f"VERSION == {lo_n}")
        elif lo == 0:
            parts.append(f"VERSION <= {hi_n}")
        elif hi == len(VERSIONS) - 1:
            parts.append(f"VERSION >= {lo_n}")
        else:
            parts.append(f"(VERSION >= {lo_n} && VERSION <= {hi_n})")
    return " || ".join(parts)


def entries():
    """[(name, versions that have it, comment)] in pool order, merged over the described versions."""
    us_pool = with_empty(read_list("us"), US_EMPTY)
    described = ["us"] + [v for v in VERSIONS if v in VERSION_LISTS]
    undescribed = [v for v in VERSIONS if v not in described]
    # One ordered list of US ids and version-only files; a version-only file sits before the US id
    # that follows it in that version.
    rows = [[f"ASSET_{i:04X}", {"us"} | set(undescribed), "no file: size 0 in gTextureRomSizes" if f is None else ""]
            for i, f in enumerate(us_pool)]
    # inserted[us_id] = rows of version-only files that come before rows[us_id]
    inserted = {}
    newest_first = [v for v in reversed(VERSIONS) if v in VERSION_LISTS]
    for version in newest_first:
        pending = []
        for uid, vid in align(version, us_pool):
            if uid is None:
                pending.append(vid)
                continue
            rows[uid][1].add(version)
            if pending:
                group = inserted.setdefault(uid, [])
                for p in pending:
                    group.append([f"ASSET_{version.upper()}_{p:04X}", {version}, ""])
                pending = []
        if pending:
            group = inserted.setdefault(len(us_pool), [])
            for p in pending:
                group.append([f"ASSET_{version.upper()}_{p:04X}", {version}, ""])
    out = []
    for uid in range(len(rows) + 1):
        out.extend(inserted.get(uid, []))
        if uid < len(rows):
            out.append(rows[uid])
    unknown = set(NAMES) - {row[0] for row in out}
    if unknown:
        sys.exit(f"NAMES has entries for ids that do not exist: {sorted(unknown)}")
    for row in out:
        row[0] = NAMES.get(row[0], row[0])
    return out


HEAD = """\
/*
 * The asset ids: one name for each file of the texture pool, in ROM order. The pool is the rzip files
 * packed back to back from compressed_ROM_START (game/Texture/TextureLoad/textureload.c); an id is the
 * index of its file, and gTextureRomSizes (game/Level/LevelModels/levelmodels.c) has one size per id.
 * Two ids have no file (size 0); the yaml lists have no line for them, and they keep their place here.
 *
 * Generated by tools/assetids.py from config/compressed.<v>.yaml: do not edit by hand.
 *
 * The number in a name is the US file number, NOT the value in another version: a value follows from
 * the order alone. EU has two files of its own, ASSET_EU_08B2 and ASSET_EU_08B3 (named by their EU
 * numbers), so in EU every id from ASSET_08B2 on is 2 higher than its US number. Write an asset id with
 * its name, never as a number. Descriptive names need evidence (tools/RENAMING.md, "Asset ids").
 */
#ifndef ASSETIDS_H
#define ASSETIDS_H

#include "version.h"

enum AssetId {
"""

TAIL = """\
    ASSET_COUNT /* the number of ids: the size of the texture tables */
};

#endif
"""


def render():
    lines = [HEAD]
    cond = None
    for name, have, comment in entries():
        c = condition(have)
        if c != cond:
            if cond is not None:
                lines.append("#endif\n")
            if c is not None:
                lines.append(f"#if {c}\n")
            cond = c
        lines.append(f"    {name},{f' /* {comment} */' if comment else ''}\n")
    if cond is not None:
        lines.append("#endif\n")
    lines.append(TAIL)
    return "".join(lines)


def main():
    text = render()
    if sys.argv[1:] == ["--check"]:
        if not HEADER.exists() or HEADER.read_text() != text:
            sys.exit(f"FAIL: {HEADER.relative_to(REPO)} differs from what tools/assetids.py writes; run it")
        print(f"OK: {HEADER.relative_to(REPO)} is up to date")
    elif sys.argv[1:]:
        sys.exit(__doc__)
    else:
        HEADER.write_text(text)
        print(f"wrote {HEADER.relative_to(REPO)}")


if __name__ == "__main__":
    main()
