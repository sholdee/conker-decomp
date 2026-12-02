#!/usr/bin/env python3
"""accounting_doc.py — write the generated parts of ACCOUNTING.md's section "Debug" from the debug yaml.

    accounting_doc.py [--repo DIR]           rewrite the generated parts of ACCOUNTING.md
    accounting_doc.py [--repo DIR] --check   fail if a generated part differs from what the inputs give

DIR is the repository to read and write (default: the one this script is in). CI runs the base branch's copy of
this script with --check on the change's committed files.

The unnamed data slices of conker/conker.debug.yaml are its .data, .rodata and .bss entries that no object owns
(type `data`, `rodata` or `bss`, without the leading dot). tools/debug_slices.tsv gives each one a kind and a note,
by section and position (the ROM offset of a .data or .rodata slice, the address of a .bss slice):
- `piece`: debug-only data that no object owns (no US twin, no reference); the note is the Bytes column;
- `slice`: a slice that no object has yet; the note is the Owner column (the object whose code reaches it);
- `asset`, `padding`, `unowned` (a piece that no object owns in US and EU either, section "EU"): not in the
  tables; the note says what it is.
From these the script writes, in ACCOUNTING.md:
- the table of pieces ("| Piece (debug) |") and the table of slices ("| Slice |"), each between the comment lines
  `<!-- generated: tools/accounting_doc.py NAME -->` and `<!-- end generated: NAME -->`;
- the Debug cell (the last) of the two summary rows that start with "| Debug-only data that no object owns" and
  "| Unnamed data slices that no object has yet": the sum of the Size column of the table, `-` for none.
The sizes, positions and neighbours (Before, After: the objects whose data ends where the slice starts and starts
where it ends, by ROM offset or by address) come from the yaml, so a change never writes these numbers by hand.
The check also fails when an unnamed slice has no row in tools/debug_slices.tsv, or a row has no slice. Writing
drops the rows that have no slice (a slice that got its object); a new slice still needs its row by hand.

Two pull requests that each change a generated part conflict in it, or merge without a conflict into numbers
that are wrong. Either way, run this script on the merge: it writes every generated part again, and it first
drops a merge conflict that lies only in generated lines (it keeps one side; the parts are written again anyway).
"""
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
VERSION = "debug"
DOC = "ACCOUNTING.md"
NOTES = "tools/debug_slices.tsv"
KINDS = ("piece", "slice", "asset", "padding", "unowned")
TABLES = {
    # name: (kind, header, total row label)
    "debug-pieces": ("piece", "| Piece (debug) | Size | Before | After | Bytes |",
                     "| Debug-only data that no object owns"),
    "debug-slices": ("slice", "| Slice | Size | Before | After | Owner (by its references) |",
                     "| Unnamed data slices that no object has yet"),
}
BEGIN = "<!-- generated: tools/accounting_doc.py {} -->"
END = "<!-- end generated: {} -->"


def data_slices(yaml_text):
    """Every .data, .rodata and .bss slice of the yaml's segments with subsegments: (section, position, size, name,
    owned). position is the ROM offset (.data, .rodata) or the address (.bss); a .data or .rodata slice runs to the
    next subsegment start or the segment's end, a .bss slice to the next .bss address or the end of the segment's
    .bss, as tools/progress.py counts them. owned is False for an unnamed slice (a type without the dot)."""
    import yaml
    segs = yaml.safe_load(yaml_text)["segments"]
    starts = [s["start"] if isinstance(s, dict) else s[0] for s in segs]
    out = []
    for i, s in enumerate(segs):
        if not isinstance(s, dict) or "subsegments" not in s:
            continue
        rom_end = next((x for x in starts[i + 1:] if isinstance(x, int)), None)
        subs = []
        for e in s["subsegments"]:
            if isinstance(e, dict):
                subs.append((e.get("start"), str(e.get("type")), e.get("vram"), e.get("name")))
            else:
                subs.append((e[0], str(e[1]), None, e[2] if len(e) > 2 else None))
        all_starts = sorted({x[0] for x in subs if isinstance(x[0], int)} | ({rom_end} if rom_end else set()))
        for start, typ, _vram, name in subs:
            if typ.lstrip(".") in ("data", "rodata"):
                nxt = next((a for a in all_starts if a > start), None)
                if nxt is not None:
                    out.append(("." + typ.lstrip("."), start, nxt - start, name, typ.startswith(".")))
        bss = [x for x in subs if x[1].lstrip(".") == "bss" and x[2] is not None]
        if bss and "bss_size" in s and rom_end is not None:
            end = s["vram"] + (rom_end - s["start"]) + s["bss_size"]
            vrams = sorted(x[2] for x in bss)
            for _start, typ, vram, name in bss:
                nxt = next((v for v in vrams if v > vram), end)
                out.append((".bss", vram, nxt - vram, name, typ.startswith(".")))
    return out


def short(name):
    """An object's name as the tables give it: the last part of its path."""
    return name.rsplit("/", 1)[-1] if name else "-"


def unnamed(slices):
    """{(section, position): (size, before, after)} of the unnamed slices. Before is the object whose slice ends
    where this one starts, After the one that starts where it ends, in the same kind of space (ROM offsets for
    .data and .rodata, addresses for .bss); `-` when no slice is there."""
    out = {}
    for kind in ("rom", "bss"):
        mine = sorted((x for x in slices if (x[0] == ".bss") == (kind == "bss")), key=lambda x: x[1])
        ends = {x[1] + x[2]: x for x in mine}
        begins = {x[1]: x for x in mine}
        for sec, pos, size, name, owned in mine:
            if owned:
                continue
            before, after = ends.get(pos), begins.get(pos + size)
            out[(sec, pos)] = (size, short(before[3]) if before and before[4] else "-",
                               short(after[3]) if after and after[4] else "-")
    return out


def read_notes(text):
    """{(section, position): (kind, note)} of tools/debug_slices.tsv: `SECTION<TAB>0xPOSITION<TAB>KIND<TAB>NOTE`."""
    notes, bad = {}, []
    for number, line in enumerate(text.splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        f = line.split("\t")
        if (len(f) != 4 or f[0] not in (".data", ".rodata", ".bss") or not re.fullmatch(r"0x[0-9A-F]+", f[1])
                or f[2] not in KINDS or not f[3].strip()):
            bad.append(f"{NOTES}:{number}: expected SECTION<TAB>0xPOSITION<TAB>KIND<TAB>NOTE (SECTION .data, .rodata "
                       f"or .bss; KIND one of {', '.join(KINDS)}), found {line!r}")
            continue
        key = (f[0], int(f[1], 16))
        if key in notes:
            bad.append(f"{NOTES}:{number}: {f[0]} {f[1]} has a row already")
        notes[key] = (f[2], f[3])
    return notes, bad


def tables(slices, notes):
    """{name: (lines of the table, total bytes)} and the problems (a slice without a row, a row without a slice)."""
    found = unnamed(slices)
    problems = [f"{NOTES}: no row for the unnamed slice {sec} 0x{pos:X} (0x{found[(sec, pos)][0]:X} bytes) of "
                f"conker/conker.{VERSION}.yaml: give it a kind and a note" for sec, pos in sorted(found) if (sec, pos) not in notes]
    problems += [f"{NOTES}: {sec} 0x{pos:X} is not an unnamed slice of conker/conker.{VERSION}.yaml: remove its row"
                 for sec, pos in sorted(notes) if (sec, pos) not in found]
    out = {}
    order = {".data": 0, ".rodata": 1, ".bss": 2}
    for name, (kind, header, _) in TABLES.items():
        rows = sorted((k for k in found if notes.get(k, ("",))[0] == kind), key=lambda k: (order[k[0]], k[1]))
        cols = header.count("|") - 1
        lines = [header, "|" + "|".join(["---", "---:"] + ["---"] * (cols - 2)) + "|"]
        total = 0
        for sec, pos in rows:
            size, before, after = found[(sec, pos)]
            total += size
            lines.append(f"| `{sec}` 0x{pos:X} | 0x{size:X} | {before} | {after} | {notes[(sec, pos)][1]} |")
        out[name] = (lines, total)
    return out, problems


def drop_conflicts(text):
    """text without the merge conflicts whose lines are all generated (inside a generated part, or a total row):
    each keeps its first side, since the parts and the totals are written again anyway. A conflict with any other
    line stays as it is, and render() then reports its markers."""
    labels = tuple(label + " " for _, _, label in TABLES.values())
    lines, out, inside, i = text.split("\n"), [], False, 0
    while i < len(lines):
        line = lines[i]
        if line.startswith("<<<<<<< "):
            mid = next((j for j in range(i + 1, len(lines)) if lines[j] == "======="), None)
            end = next((j for j in range(mid or i, len(lines)) if lines[j].startswith(">>>>>>> ")), None) if mid else None
            if end is not None:
                base = next((j for j in range(i + 1, mid) if lines[j].startswith("||||||| ")), mid)
                body = lines[i + 1:base] + lines[base + 1:mid] + lines[mid + 1:end]
                generated = all((inside or l.startswith(labels)) and not l.startswith("<!-- ") for l in body)
                out += lines[i + 1:base] if generated else lines[i:end + 1]
                i = end + 1
                continue
        if line.startswith("<!-- generated: "):
            inside = True
        elif line.startswith("<!-- end generated: "):
            inside = False
        out.append(line)
        i += 1
    return "\n".join(out)


def render(doc, parts):
    """doc with every generated part written from parts ({name: (lines, total)}). Problems for a part or a total row
    that is missing or there twice, and for merge conflict markers that remain."""
    problems = []
    lines = doc.split("\n")
    for name, (body, total) in parts.items():
        b = [i for i, l in enumerate(lines) if l == BEGIN.format(name)]
        e = [i for i, l in enumerate(lines) if l == END.format(name)]
        if len(b) != 1 or len(e) != 1 or e[0] < b[0]:
            problems.append(f"{DOC}: need one `{BEGIN.format(name)}` and, after it, one `{END.format(name)}`")
            continue
        lines[b[0] + 1:e[0]] = body
        label = TABLES[name][2]
        rows = [i for i, l in enumerate(lines) if l.startswith(label + " ")]
        if len(rows) != 1:
            problems.append(f"{DOC}: {len(rows)} summary rows start with \"{label}\" (need one)")
            continue
        cells = lines[rows[0]].rstrip().rstrip("|").split("|")
        cells[-1] = f" {total:,d} " if total else " - "
        lines[rows[0]] = "|".join(cells) + "|"
    out = "\n".join(lines)
    if re.search(r"^(<<<<<<<|=======|>>>>>>>)( |$)", out, re.M):
        problems.append(f"{DOC}: merge conflict markers outside the generated parts: resolve them by hand")
    return out, problems


def prune_notes(text, found):
    """text of tools/debug_slices.tsv without the rows whose slice is not an unnamed slice of the yaml any more."""
    out = []
    for line in text.splitlines(keepends=True):
        f = line.rstrip("\n").split("\t")
        if not line.startswith("#") and len(f) == 4 and re.fullmatch(r"0x[0-9A-F]+", f[1]) \
                and (f[0], int(f[1], 16)) not in found:
            continue
        out.append(line)
    return "".join(out)


def main():
    global REPO
    args = sys.argv[1:]
    if args[:1] == ["--repo"] and len(args) > 1:
        REPO = Path(args[1])
        args = args[2:]
    check = args == ["--check"]
    if args and not check:
        sys.exit(__doc__.split("\n\n")[1])
    notes_text = (REPO / NOTES).read_text()
    notes, problems = read_notes(notes_text)
    slices = data_slices((REPO / "conker" / f"conker.{VERSION}.yaml").read_text())
    if not check and not problems:
        # a slice that got its object has no row any more: writing drops its row (--check fails on it)
        pruned = prune_notes(notes_text, unnamed(slices))
        if pruned != notes_text:
            (REPO / NOTES).write_text(pruned)
            print(f"wrote {NOTES} (dropped the rows of slices that the yaml no longer has)")
            notes, problems = read_notes(pruned)
    parts, more = tables(slices, notes)
    problems += more
    doc = (REPO / DOC).read_text()
    new, more = render(doc if check else drop_conflicts(doc), parts)
    problems += more
    if check and new != doc and not more:
        problems.append(f"{DOC}: the generated parts of section \"Debug\" are not what the yaml and {NOTES} give: "
                        "run tools/accounting_doc.py and commit the result")
    if not check and not more:
        if new != doc:
            (REPO / DOC).write_text(new)
            print(f"wrote {DOC}")
    if problems:
        sys.exit("FAIL:\n  " + "\n  ".join(problems))
    if check:
        print(f"OK: the generated parts of {DOC} are up to date")


if __name__ == "__main__":
    main()
