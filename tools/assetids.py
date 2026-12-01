#!/usr/bin/env python3
"""assetids.py — write conker/include/assetids.h, the enum of every asset id, from the asset lists.

    assetids.py [--repo DIR]           write the header and conker/assetsyms.<v>.txt
    assetids.py [--repo DIR] --check   fail if a committed file differs from what the inputs give, or if
                                       the code of conker/src does not use an id in symbol form (a
                                       mention in a comment or a string literal is not a use)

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
conker/include/version.h, oldest first. A version other than US is described once config/assetids.txt
has a line for it (`empty`, `insert`, `drop` or `changed`), which is done when its code is split (EU
today). The pool of a version that is not described is not known here, so the header stops its build
with an #error (debug and ECTS today: their yaml lists have 7808 and 8427 files, US 7760), and there is
no conker/assetsyms.<v>.txt for it. Their builds link no C today. In the enum's #if tests, a version
that is not described counts as one that has every US file and no other.

The text of the header's opening comment that names ids (the empty slots, each version's own files
and the shift they give, the versions that are not described) is generated from config/assetids.txt.

To describe another version (debug, ECTS):
1. Add its lines to config/assetids.txt: `empty` (its empty slots, by its own ids), and its edits
   relative to the US list, by US id: `insert V US_ID N` for N files of its own before US file US_ID,
   `drop V US_ID N` for N US files from US_ID on that it does not have, and `changed V US_ID` for a US
   file whose bytes differ in that version (same id, other sizes).
2. Run this script. It fails unless every pair of aligned files has the same compressed and
   uncompressed sizes in the two yaml lists (or is marked changed) and the counts add up. The #error
   for that version goes away.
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
                if w[1] != "us":
                    VERSION_LISTS.setdefault(w[1], {"edits": []})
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


# A version with more edits than this is described by its counts in the header's opening comment.
SUMMARY_EDITS = 100

NUMBERS = "zero one two three four five six seven eight nine ten eleven twelve".split()


def number(n):
    return NUMBERS[n] if n < len(NUMBERS) else str(n)


def names_of(keys):
    keys = [name(k) for k in keys]
    return keys[0] if len(keys) == 1 else ", ".join(keys[:-1]) + " and " + keys[-1]


def head_text(rows):
    """The paragraphs of the header's opening comment that follow from config/assetids.txt."""
    empty = EMPTY.get("us", [])
    first = (f"{number(len(empty)).capitalize()} {'id has' if len(empty) == 1 else 'ids have'} no file in US "
             f"(size 0: {names_of(f'{i:04X}' for i in sorted(empty))}); the yaml lists have no line for "
             f"{'it' if len(empty) == 1 else 'them'}, and {'it keeps its' if len(empty) == 1 else 'they keep their'} "
             "place here.")
    for v in VERSIONS:
        if v in VERSION_LISTS and sorted(EMPTY.get(v, [])) != sorted(empty):
            ids = ", ".join(f"0x{i:X}" for i in sorted(EMPTY.get(v, []))) or "none"
            first += f" The empty slots of {v.upper()} are its ids {ids}."
    later = ["The number in a name is the US file number, NOT the value in another version: a value follows "
             "from the order alone."]
    us_keys = [row[0] for row in rows if "us" in row[1]]
    for v in [v for v in VERSIONS if v in VERSION_LISTS]:
        own = [row[0] for row in rows if row[1] == {v}]
        edits = VERSION_LISTS[v]["edits"]
        if len(edits) > SUMMARY_EDITS:
            # too many to name one by one (ECTS): the counts; config/assetids.txt has every edit
            n_drop = sum(e[2] for e in edits if e[0] == "drop")
            n_changed = sum(1 for e in edits if e[0] == "changed")
            later.append(f"{v.upper()} differs from US in {len(edits)} places (config/assetids.txt lists them): "
                         f"it has {len(own)} files of its own (ASSET_{v.upper()}_<id>, named by their {v.upper()} "
                         f"numbers), it does not have {n_drop} US files, and {n_changed} US files have other bytes "
                         f"in {v.upper()} (the same file, the same place). The #if tests below give every "
                         f"{v.upper()} value.")
            continue
        steps, shift = [], 0
        for e in sorted((e for e in VERSION_LISTS[v]["edits"] if e[0] != "changed"), key=lambda e: e[1]):
            shift += e[2] if e[0] == "insert" else -e[2]
            steps.append((e[1] + (e[2] if e[0] == "drop" else 0), e[1], shift))  # (first US id it shifts, edit, shift)
        parts = []
        if own:
            parts.append(f"{v.upper()} has {number(len(own))} file{'s' if len(own) > 1 else ''} of its own, "
                         f"{names_of(own)} (named by {'their' if len(own) > 1 else 'its'} {v.upper()} "
                         f"number{'s' if len(own) > 1 else ''})")
        for e in sorted(e for e in VERSION_LISTS[v]["edits"] if e[0] == "drop"):
            span = [f"{i:04X}" for i in range(e[1], e[1] + e[2])]
            parts.append(f"{v.upper()} does not have {names_of(span) if len(span) <= 2 else f'{name(span[0])} to {name(span[-1])}'}")
        changed = [f"{e[1]:04X}" for e in VERSION_LISTS[v]["edits"] if e[0] == "changed"]
        if changed:
            parts.append(f"{names_of(changed)} {'has' if len(changed) == 1 else 'have'} other bytes in {v.upper()} "
                         "(the same file, the same place)")
        if not steps:
            if parts:
                later.append("; ".join(parts) + ".")
            continue
        ranges = []
        for k, (at, _, sh) in enumerate(steps):
            word = "higher" if sh > 0 else "lower"
            if k + 1 < len(steps):
                end = f"{steps[k + 1][1] - 1:04X}"
                where = f"from {name(f'{at:04X}')} to {name(end)}" if at < steps[k + 1][1] else None
            else:
                where = f"from {name(f'{at:04X}')} on" if at < len(us_keys) else None
            if where and sh:
                ranges.append(f"every id {where} is {abs(sh)} {word} than its US number")
        sentence = "; ".join(parts)
        if ranges:
            sentence += (", so in " if sentence else f"In ") + f"{v.upper()} " + ", and ".join(ranges)
        later.append(sentence + ".")
    later.append("Write an asset id with its name, never as a number. A descriptive name extends the neutral one "
                 "(ASSET_0A48_<TYPE>_<NAME>) and needs evidence (tools/RENAMING.md, \"Asset ids\").")
    missing = [v if v == "debug" else v.upper() for v in VERSIONS if v not in described_versions()]
    if missing:
        later.append(f"config/assetids.txt does not describe {names_list(missing)} yet, so this header stops "
                     f"{'its build' if len(missing) == 1 else 'their builds'} with #error (tools/assetids.py "
                     "says how to add a version).")
    return first, " ".join(later)


def names_list(words):
    return words[0] if len(words) == 1 else ", ".join(words[:-1]) + " and " + words[-1]


def wrap(text, width=101):
    """The comment lines (" * ...") of a paragraph."""
    out, line = [], ""
    for word in text.split():
        if line and len(line) + 1 + len(word) > width:
            out.append(line)
            line = word
        else:
            line = f"{line} {word}" if line else word
    out.append(line)
    return "".join(f" * {l}\n" for l in out)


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
{first} *
 * Generated by tools/assetids.py from config/compressed.<v>.yaml and config/assetids.txt: do not edit
 * by hand.
 *
{later} */
#ifndef ASSETIDS_H
#define ASSETIDS_H

#include <ultra64.h>
#include "version.h"
{error}
enum AssetId {{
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
    first, later = head_text(rows)
    missing = set(VERSIONS) - set(described_versions())
    error = ""
    if missing:
        error = (f"\n#if {condition(missing)}\n#error \"assetids.h does not describe this version yet: add its lines "
                 "to config/assetids.txt (tools/assetids.py)\"\n#endif\n")
    lines = [HEAD.format(first=wrap(first), later=wrap(later), error=error)]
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


COMMENT_OR_LITERAL = re.compile(r'//[^\n]*|/\*.*?(?:\*/|$)|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)


def code_only(text):
    """The C text without its comments and string and character literals: a name there is not a use."""
    return COMMENT_OR_LITERAL.sub(" ", text)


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
            used |= set(re.findall(r"\bAssetSym_(\w+)", code_only(f.read_text(errors="replace"))))
        unused = [k for k in SYMBOLS if name(k, "") not in used]
        fails = [f"{', '.join(bad)} differ from what tools/assetids.py writes; run it"] if bad else []
        if unused:
            fails.append(f"{INPUTS} lists ids in symbol form that the code of conker/src does not use (a "
                         f"comment or string is not a use): {', '.join(unused)}")
        if fails:
            sys.exit("FAIL: " + "\nFAIL: ".join(fails))
        print(f"OK: {', '.join(files)} are up to date")
    elif args:
        sys.exit(__doc__)
    else:
        for p, t in files.items():
            (REPO / p).write_text(t)
            print(f"wrote {p}")
        missing = [v for v in VERSIONS if v not in described_versions()]
        if missing:
            print(f"NOTE: {INPUTS} does not describe {', '.join(missing)}: {HEADER} stops "
                  f"{'its build' if len(missing) == 1 else 'their builds'} with #error")


if __name__ == "__main__":
    main()
