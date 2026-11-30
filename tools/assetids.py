#!/usr/bin/env python3
"""assetids.py — write conker/include/assetids.h, the enum of every asset id, from the asset lists.

    assetids.py [--repo DIR]           write the header and conker/assetsyms.<v>.txt
    assetids.py [--repo DIR] --check   fail if a committed file differs from what the inputs give, or if
                                       an id in symbol form is not used in conker/src

DIR is the repository to read and write (default: the one this script is in). CI runs the base branch's
copy of this script on the change's tree.

An asset id is the index of a file in the texture pool: the rzip files packed back to back from
compressed_ROM_START (game/Texture/TextureLoad/textureload.c), whose stored sizes are gTextureRomSizes
(game/Level/LevelModels/levelmodels.c). config/compressed.<v>.yaml lists those files in ROM order. The
enum names every id in that order, so each value follows from the order alone, in every version.

The ids that code loads as a symbol address (a lui/addiu pair with relocations) also have a symbol
form: the header declares `extern u8 AssetSym_<key>[];`, and conker/assetsyms.<v>.txt (one per version
with a code split, a linker script that conker/Makefile passes with -T) gives each its value there.

Names: ASSET_<US id>, 4 upper-case hex digits (ASSET_0909 is US file 0x909). A file that US does not
have is named after the newest version that has it, with that version's id: ASSET_EU_08B2 is EU file
0x8B2. A descriptive name extends the neutral one and keeps the number, ASSET_0A48_<TYPE>_<NAME>,
only with evidence (tools/RENAMING.md, "Asset ids").

Inputs: config/compressed.<v>.yaml (only the order of the files, and their sizes to check the alignment
of two lists) and config/assetids.txt (empty slots, version edits, the ids in symbol form, descriptive
names; its header has the line forms). Nothing here reads the ROM. The versions are those of
conker/include/version.h, oldest first. A version other than US is described only when its code is
split (EU today); a version with no lines takes the US list unchanged.

To describe another version (debug, ECTS):
1. Add its lines to config/assetids.txt: `empty` (its empty slots, by its own ids), and its edits
   relative to the US list, by US id: `insert V US_ID N` for N files of its own before US file US_ID,
   `drop V US_ID N` for N US files from US_ID on that it does not have, and `changed V US_ID` for a US
   file whose bytes differ in that version (same id, other sizes).
2. Run this script. It fails unless every pair of aligned files has the same compressed and
   uncompressed sizes in the two yaml lists (or is marked changed) and the counts add up.
3. Check the values against that version's game (its gTextureRomSizes and the ids its code uses).
A file that only some versions have goes under an #if on the ordered VERSION of version.h: an
unbroken range of versions gives `VERSION >= VERSION_X`, `VERSION <= VERSION_X`, `VERSION == VERSION_X`
or both bounds; any other set gives the || of its ranges.

Plain Python with no third-party module, deterministic output.
"""
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent   # --repo DIR changes it (CI checks the change's tree)
HEADER = "conker/include/assetids.h"
SYMFILE = "conker/assetsyms.{}.txt"   # per version with a code split
INPUTS = "config/assetids.txt"

# The versions of conker/include/version.h, in its order (oldest first).
VERSIONS = ["ects", "debug", "us", "eu"]

# Filled from config/assetids.txt by read_inputs().
EMPTY = {}            # version -> [its own ids of the empty slots]
VERSION_LISTS = {}    # other version -> {"edits": [(kind, us_id, n)]}
SYMBOLS = []          # keys of the ids in symbol form
NAMES = {}            # key -> descriptive suffix


def read_inputs():
    path = REPO / INPUTS
    keyform = re.compile(r"^(?:[0-9A-F]{4}|(?:%s)_[0-9A-F]{4})$" % "|".join(v.upper() for v in VERSIONS))
    for n, line in enumerate(path.read_text().splitlines(), 1):
        w = line.split("#", 1)[0].split()
        if not w:
            continue
        where = f"{INPUTS}:{n}"
        try:
            if w[0] == "empty" and w[1] in VERSIONS and len(w) > 2:
                EMPTY.setdefault(w[1], []).extend(int(x, 16) for x in w[2:])
            elif w[0] in ("insert", "drop") and w[1] in VERSIONS and w[1] != "us" and len(w) == 4:
                VERSION_LISTS.setdefault(w[1], {"edits": []})["edits"].append((w[0], int(w[2], 16), int(w[3])))
            elif w[0] == "changed" and w[1] in VERSIONS and w[1] != "us" and len(w) == 3:
                VERSION_LISTS.setdefault(w[1], {"edits": []})["edits"].append(("changed", int(w[2], 16)))
            elif w[0] == "symbol" and len(w) > 1 and all(keyform.match(k) for k in w[1:]):
                SYMBOLS.extend(w[1:])
            elif w[0] == "name" and len(w) == 3 and keyform.match(w[1]) and re.fullmatch(r"[A-Z0-9_]+", w[2]):
                if w[1] in NAMES:
                    sys.exit(f"{where}: a second name for {w[1]}")
                NAMES[w[1]] = w[2]
            else:
                sys.exit(f"{where}: cannot read {line.strip()!r}")
        except ValueError:
            sys.exit(f"{where}: cannot read {line.strip()!r}")
    for v in VERSION_LISTS:
        VERSION_LISTS[v]["empty"] = EMPTY.get(v, [])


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
    us_pool = with_empty(read_list("us"), EMPTY.get("us", []))
    described = ["us"] + [v for v in VERSIONS if v in VERSION_LISTS]
    undescribed = [v for v in VERSIONS if v not in described]
    # One ordered list of US ids and version-only files; a version-only file sits before the US id
    # that follows it in that version.
    rows = [[f"{i:04X}", {"us"} | set(undescribed), "no file: size 0 in gTextureRomSizes" if f is None else ""]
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
                    group.append([f"{version.upper()}_{p:04X}", {version}, ""])
                pending = []
        if pending:
            group = inserted.setdefault(len(us_pool), [])
            for p in pending:
                group.append([f"{version.upper()}_{p:04X}", {version}, ""])
    out = []
    for uid in range(len(rows) + 1):
        out.extend(inserted.get(uid, []))
        if uid < len(rows):
            out.append(rows[uid])
    keys = {row[0] for row in out}
    for what, table in (("NAMES", NAMES), ("SYMBOLS", SYMBOLS)):
        unknown = set(table) - keys
        if unknown:
            sys.exit(f"{what} has entries for ids that do not exist: {sorted(unknown)}")
    if len(set(SYMBOLS)) != len(SYMBOLS):
        sys.exit("SYMBOLS lists an id twice")
    return out


def name(key, prefix="ASSET_"):
    """The name of id `key` ("0A48", "EU_08B2"): neutral, or extended by its descriptive part."""
    return prefix + key + (f"_{NAMES[key]}" if key in NAMES else "")


def described_versions():
    return [v for v in VERSIONS if v == "us" or v in VERSION_LISTS]


def values(rows, version):
    """{key: value in `version`}: the index of the id among the ids that version has."""
    out, n = {}, 0
    for key, have, _ in rows:
        if version in have:
            out[key] = n
            n += 1
    return out


HEAD = """\
/*
 * The asset ids: one name for each file of the texture pool, in ROM order. The pool is the rzip files
 * packed back to back from compressed_ROM_START (game/Texture/TextureLoad/textureload.c); an id is the
 * index of its file, and gTextureRomSizes (game/Level/LevelModels/levelmodels.c) has one size per id.
 * Two ids have no file (size 0); the yaml lists have no line for them, and they keep their place here.
 *
 * Generated by tools/assetids.py from config/compressed.<v>.yaml and config/assetids.txt: do not edit
 * by hand.
 *
 * The number in a name is the US file number, NOT the value in another version: a value follows from
 * the order alone. EU has two files of its own, ASSET_EU_08B2 and ASSET_EU_08B3 (named by their EU
 * numbers), so in EU every id from ASSET_08B2 on is 2 higher than its US number. Write an asset id with
 * its name, never as a number. A descriptive name extends the neutral one (ASSET_0A48_<TYPE>_<NAME>) and
 * needs evidence (tools/RENAMING.md, "Asset ids").
 */
#ifndef ASSETIDS_H
#define ASSETIDS_H

#include <ultra64.h>
#include "version.h"

enum AssetId {
"""

SYMS_HEAD = """\
    ASSET_COUNT /* the number of ids: the size of the texture tables */
};

/*
 * The ids that code loads as a symbol address. In the ROM, code that passes one of these ids builds it
 * with a lui/addiu pair that has relocations (screen_drawOverlay: lui a0,%hi(id); addiu a0,a0,%lo(id)),
 * where a constant compiles to one li. So Rare's code took these ids as the addresses of link-time
 * symbols, and the code here does the same: (s32)AssetSym_0A48 is id ASSET_0A48. The decompilations of
 * Banjo-Kazooie, Perfect Dark, Diddy Kong Racing and Donkey Kong 64 write ids as enums or #defines and
 * needed no such symbols. tools/assetids.py writes their values for each version into
 * conker/assetsyms.<v>.txt, which the link reads. Only the ids that code uses in this form are here
 * (config/assetids.txt). Tables and other constants use the enum.
 */
"""

TAIL = """\

#endif
"""


def with_conditions(items, lines, fmt):
    """Append fmt(item) for each (item, versions) of items, each run of one #if condition under it."""
    cond = None
    for item, have in items:
        c = condition(have)
        if c != cond:
            if cond is not None:
                lines.append("#endif\n")
            if c is not None:
                lines.append(f"#if {c}\n")
            cond = c
        lines.append(fmt(item))
    if cond is not None:
        lines.append("#endif\n")


def render():
    """{path relative to the repository: text} of every file this script writes."""
    rows = entries()
    lines = [HEAD]
    with_conditions([((key, comment), have) for key, have, comment in rows], lines,
                    lambda it: f"    {name(it[0])},{f' /* {it[1]} */' if it[1] else ''}\n")
    lines.append(SYMS_HEAD)
    syms = set(SYMBOLS)
    with_conditions([(key, have) for key, have, _ in rows if key in syms], lines,
                    lambda key: f"extern u8 {name(key, 'AssetSym_')}[];\n")
    lines.append(TAIL)
    out = {HEADER: "".join(lines)}
    for v in described_versions():
        vals = values(rows, v)
        text = [f"/* The values of the asset id symbols of include/assetids.h in {v.upper()} (the id's place in "
                f"{v.upper()}'s pool).\n   Generated by tools/assetids.py: do not edit by hand. */\n"]
        for key, have, _ in rows:
            if key in syms and v in have:
                text.append(f"{name(key, 'AssetSym_')} = 0x{vals[key]:X};\n")
        out[SYMFILE.format(v)] = "".join(text)
    return out


def main():
    global REPO
    args = sys.argv[1:]
    if args[:1] == ["--repo"] and len(args) > 1:
        REPO = Path(args[1]).resolve()
        args = args[2:]
    read_inputs()
    files = render()
    if args == ["--check"]:
        bad = [p for p, t in files.items() if not (REPO / p).exists() or (REPO / p).read_text() != t]
        used = set()
        for f in sorted((REPO / "conker" / "src").rglob("*.[ch]")):
            used |= set(re.findall(r"\bAssetSym_(\w+)", f.read_text(errors="replace")))
        unused = [k for k in SYMBOLS if name(k, "") not in used]
        if unused:
            bad.append(f"{INPUTS} (ids in symbol form that conker/src does not use: {', '.join(unused)})")
        if bad:
            sys.exit(f"FAIL: {', '.join(bad)} differ from what tools/assetids.py writes; run it")
        print(f"OK: {', '.join(files)} are up to date")
    elif args:
        sys.exit(__doc__)
    else:
        for p, t in files.items():
            (REPO / p).write_text(t)
            print(f"wrote {p}")


if __name__ == "__main__":
    main()
