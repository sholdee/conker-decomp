#!/usr/bin/env python3
"""Compares the ROM data table of a build with the table that the extract gives (port/tools/romdata.py).

    romdata_table_check.py STUBSDIR CONKER

The build writes the table from committed files only (STUBSDIR/romdata_tab.c and romdata.txt). This check
also reads the US extract (CONKER/asm/data) that `make extract` writes from the user's ROM. It compares the
two tables for the same symbols:

- the same objects are loaded, and the same symbols stay trap stubs;
- each object has the same ROM offset, N64 address, declared type, width, pointer flag, source and section;
- each object has the same size, with one allowed difference: a string (`char []`) whose size the committed
  files give only as its extent. Its extract size counts the characters that spimdisasm printed. Its new size
  also counts the bytes up to the next object, and the extract must show that these bytes are zero. The check
  lists each such object;
- the extent of every object that has no complete declared type equals the distance in the extract from its
  label to the next label (or to the end of the data file). So no label of the extract lies inside an extent
  that the committed files give.

With no extract it exits with status 77 (skipped) and says so: the comparison needs the extract, and the
extract needs the ROM.
"""
import re
import sys
from pathlib import Path

from romdata_extract import US_DATA_DIR, us_extract_files

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import romdata  # noqa: E402

ROW = re.compile(r'\s*\{"(\w+)", 0x([0-9A-F]+), 0x([0-9A-F]+), 0x([0-9A-F]+), "(\w*)", (\d+), (\d+), (\d+), (\d+)\},')


def old_classify(names, conker):
    """Classify symbols from the US extract and the hand-written .s files."""
    conker = Path(conker)
    segs = romdata.segments(conker / "conker.us.yaml")
    walk = lambda root, *pats: sorted(f for p in pats for f in (conker / root).rglob(p))  # noqa: E731
    objs = romdata.find_objects(names, us_extract_files(conker) + walk("src", "*.s"))
    decls = romdata.find_declarations(names, walk("src", "*.c", "*.h") + walk("include", "*.c", "*.h"))
    loadable, stubs = {}, set()
    for n in names:
        if n not in objs:
            stubs.add(n)
            continue
        rom, vram, size, _, section = objs[n]
        seg = [x for x in segs if rom is not None and x[1] <= rom][-1:]
        if (rom is not None and (not seg or seg[0][0] not in romdata.SOURCES or seg[0][2] is None)) or \
                rom is None or size == 0 or not romdata.RAM_BASE <= vram < romdata.RAM_END or \
                vram + size > romdata.RAM_END or n not in decls:
            stubs.add(n)
            continue
        base, stars, _ = decls[n]
        sname, _, svram = seg[0]
        src = romdata.SOURCES[sname]
        if stars or base in romdata.POINTER_TYPEDEFS:
            t = ("", 4, 1)
        elif base in romdata.SCALARS:
            t = ("", romdata.SCALARS[base], 0)
        else:
            t = (re.sub(r"^(struct|union)\s+", "", base), 0, 0)
        loadable[n] = (rom if src == 0 else vram - svram, vram, size) + t + (src, 1 if section == ".rodata" else 0)
    return loadable, stubs


def extract_extents(conker):
    """{label: (extent, bytes)} of the extract's data files. The extent is the distance up to the next label of
    the file, or up to the end of the file's values rounded up to 4 (the data subsegments start and end on 4-byte
    addresses, `subalign: 4`). The bytes are those that the file prints in its comments from the label on."""
    out = {}
    for f in us_extract_files(conker):
        labels, end, data = [], None, {}
        for line in f.read_text(errors="replace").splitlines():
            m = re.match(r"\s*(?:glabel|dlabel)\s+(\w+)", line)
            if m:
                labels.append([m.group(1), None])
                data[m.group(1)] = bytearray()
                continue
            # the bytes: `/* ROM VRAM BYTES */ .word ...`, or for a string `/* ROM VRAM */ .asciz "..."` and then
            # a line `/* BYTES */`
            h = re.match(r"\s*/\*\s*(?:[0-9A-F]+\s+[0-9A-F]+\s+([0-9A-F]+)\s*\*/\s*\.|([0-9A-F]+)\s*\*/\s*$)", line)
            if h and labels:
                data[labels[-1][0]] += bytes.fromhex(h.group(1) or h.group(2))
            v = romdata.VALUE.match(line)
            if v:
                a = int(v.group(2), 16)
                if labels and labels[-1][1] is None:
                    labels[-1][1] = a
                end = a + romdata.value_size(v.group(3), v.group(4))
        labels = [x for x in labels if x[1] is not None]
        for (n, a), (_, b) in zip(labels, labels[1:]):
            out[n] = (b - a, bytes(data[n]))
        if labels:
            out[labels[-1][0]] = (((end + 3) & ~3) - labels[-1][1], bytes(data[labels[-1][0]]))
    return out


def main():
    stubs_dir, conker = Path(sys.argv[1]), Path(sys.argv[2])
    if not us_extract_files(conker):
        print("romdata_table_check: skipped: no US extract in %s. `make extract` makes it from the US ROM."
              % (conker / US_DATA_DIR))
        return 77
    new = {m.group(1): (int(m.group(2), 16), int(m.group(3), 16), int(m.group(4), 16), m.group(5), int(m.group(6)),
                        int(m.group(7)), int(m.group(8)), int(m.group(9)))
           for m in map(ROW.match, (stubs_dir / "romdata_tab.c").read_text().splitlines()) if m and m.group(1)}
    how, new_stubs = {}, set()
    for line in (stubs_dir / "romdata.txt").read_text().splitlines():
        p = line.split()
        if p[0] == "rom":
            how[p[1]] = p[5]
        else:
            new_stubs.add(p[1].rstrip(":"))
    old, old_stubs = old_classify(sorted(set(new) | new_stubs), conker)
    extents = extract_extents(conker)
    errors, padded = [], []
    for n in sorted(set(new) ^ set(old)):
        errors.append("%s: loaded only by the %s table" % (n, "new" if n in new else "old"))
    for n in sorted(new_stubs ^ old_stubs):
        errors.append("%s: a trap stub only in the %s table" % (n, "new" if n in new_stubs else "old"))
    for n in sorted(set(new) & set(old)):
        a, b = new[n], old[n]
        if a[:2] + a[3:] != b[:2] + b[3:]:
            errors.append("%s: new %s, old %s" % (n, a, b))
        ext, raw = extents.get(n, (None, b""))
        if how[n] == "extent" and ext != a[2]:
            errors.append("%s: its extent 0x%X differs from the extract's 0x%X" % (n, a[2], ext or 0))
        if a[2] != b[2]:
            if how[n] == "extent" and a[4] == 1 and a[3] == "" and b[2] < a[2] and len(raw) == a[2] and \
                    not any(raw[b[2]:]):
                padded.append("%s 0x%X (extract 0x%X)" % (n, a[2], b[2]))
            else:
                errors.append("%s: size 0x%X, the extract gives 0x%X" % (n, a[2], b[2]))
    for e in errors:
        print("romdata_table_check: " + e)
    counts = {k: sum(1 for n in new if how[n] == k) for k in ("declared", "asm", "extent")}
    print("romdata_table_check: %d objects, %d stubs. Sizes: %d declared, %d from hand-written .s files, %d extents "
          "(each equals the distance to the next label of the extract)." % (len(new), len(new_stubs), counts["declared"],
                                                                           counts["asm"], counts["extent"]))
    print("romdata_table_check: %d objects equal the extract's table in every field. %d strings differ only in "
          "size: the extent counts the zero bytes up to the next object:" % (len(new) - len(padded), len(padded)))
    for p in padded:
        print("    " + p)
    print("romdata_table_check: %s" % ("FAIL" if errors or not new else "PASS"))
    return 1 if errors or not new else 0


if __name__ == "__main__":
    sys.exit(main())
