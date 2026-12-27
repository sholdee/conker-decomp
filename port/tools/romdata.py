"""The game data that the matching build takes from the ROM (ADR 0013).

port/tools/genstubs.py uses this module for each data symbol that nothing defines. It finds the symbol in the
matching tree's committed files, with no hand list. It reads no file that git ignores, so the build needs no
ROM and no file made from one (`make extract` writes only ignored files):

- the split (`conker.us.yaml`): its segments, and the subsegments that the matching build takes from the ROM as
  they are (type `data` or `rodata`, with no C file). A subsegment gives the section and the ROM offset.
- the N64 address: `symbol_addrs.us.txt`, or the address in the name (`D_8009E470`).
- the size: the declared type, when it is complete (a scalar, a pointer, or an array with a number as its
  bound). Otherwise the extent: the bytes from the address up to the next address that the committed files
  know (a symbol of `symbol_addrs.us.txt`, a `D_` name of the game source, a label of a hand-written .s file),
  or up to the end of the subsegment. The extent of a string includes the zero bytes that align the next
  object, which the N64 also holds there.
- the declared type: the `extern` declarations of the game source (`conker/src/**/*.c`, `conker/include`).
  A scalar type gives the width of each value. A struct type is converted by the generic converter
  (port/src/data/typeconv.c) at run time. A pointer type gets the pointer flag.
- hand-written .s files under conker/src hold their data as text, with the ROM offset and the N64 address of
  each value in a comment (`/* 22D014 80088554 00000000 */ .word 0x00000000`). For a label there, the file
  gives the address, the size and the section.

An object is loadable when it has a ROM offset, an N64 address in the RAM that the platform maps at
0x80000000 (ADR 0012), a size and a declared type that the loader can convert. The port links the symbol at
its N64 address, and port/src/data/romdata.c copies the bytes from the user's ROM there at start-up and converts
them. A pointer in the data then stays valid when it points at another object that is loaded at its N64
address, or at RAM that the port keeps at its N64 address. The loader lists the others.

port/tests/romdata_table_check.py compares the table with the one that the extract gives, where an extract
exists.
"""
import bisect
import re
import subprocess
from pathlib import Path

VERSION_SUFFIX = re.compile(r"_(debug|eu|ects)\.s$")
VALUE = re.compile(r"\s*/\*\s*([0-9A-Fa-f]+)\s+([0-9A-Fa-f]+)\b[^*]*\*/\s*\.(word|short|half|byte|float|double|"
                   r"asciz|ascii|space)\s+(.*)$")
RAM_BASE, RAM_END = 0x80000000, 0x80800000
SCALARS = {"char": 1, "u8": 1, "s8": 1, "unsigned char": 1, "signed char": 1,
           "u16": 2, "s16": 2, "short": 2, "unsigned short": 2,
           "u32": 4, "s32": 4, "f32": 4, "float": 4, "int": 4, "unsigned int": 4, "long": 4, "unsigned long": 4,
           "unsigned": 4,
           "u64": 8, "s64": 8, "f64": 8, "double": 8, "long long": 8}
POINTER_TYPEDEFS = {"OSMesg"}  # typedef void *OSMesg (PR/os_message.h)
# The subsegment types that splat writes from the ROM's bytes, with the section that each one is in.
EXTRACTED = {"data": ".data", "rodata": ".rodata"}
# Where the program gets each segment's data. init_data is stored as it is in the ROM, at its split offset, and
# the N64's boot copies it to RAM. game_data is packed (game_us_rzip): boot_entry unpacks it after the cold-reset
# clear, so the port takes these objects from that unpacking (port_loadGameData).
SOURCES = {"init_data": 0, "game_data": 1}


def value_size(kind, arg):
    if kind in ("word", "float"):
        return 4 * (arg.count(",") + 1)
    if kind in ("short", "half"):
        return 2 * (arg.count(",") + 1)
    if kind == "byte":
        return arg.count(",") + 1
    if kind == "double":
        return 8 * (arg.count(",") + 1)
    if kind == "space":
        return int(arg.split(",")[0], 0)
    s = bytes(arg.strip()[1:-1], "latin-1").decode("unicode_escape")  # asciz / ascii
    return len(s) + (1 if kind == "asciz" else 0)


def tracked_files(root):
    """The files under root that git tracks, and the new files that git does not ignore. Stops if git cannot
    list them: a directory walk would also read the files that git ignores, such as the extract."""
    root = Path(root)
    r = subprocess.run(["git", "-C", str(root), "ls-files", "-z", "--cached", "--others", "--exclude-standard",
                        "--", "."], capture_output=True)
    if r.returncode != 0:
        raise SystemExit("romdata: git cannot list the files of %s: %s" % (root, r.stderr.decode(errors="replace")))
    return sorted({root / p for p in r.stdout.decode().split("\0") if p and (root / p).is_file()})


def split_layout(text):
    """[(name, start, vram, [(start, type, vram)])] of the top-level entries of the split, in order, each with
    its subsegments. `start` is an offset in the unpacked image that the split describes, not in the ROM. An
    entry with no name (the end of the file) has name None."""
    segs, cur = [], None
    for line in text.splitlines():
        line = line.split("#")[0].rstrip()
        m = re.match(r"  - (?:name:\s*(\w+)|\[(0x[0-9A-Fa-f]+))", line)
        if m:
            cur = [m.group(1), int(m.group(2), 16) if m.group(2) else None, None, []]
            segs.append(cur)
            continue
        m = re.match(r"    (start|vram):\s*(0x[0-9A-Fa-f]+)", line)
        if m and cur is not None:
            cur[1 if m.group(1) == "start" else 2] = int(m.group(2), 16)
            continue
        m = re.match(r"      - \[(0x[0-9A-Fa-f]+)(?:,\s*([\w.]+))?", line)
        if m and cur is not None:
            cur[3].append((int(m.group(1), 16), m.group(2), None))
            continue
        m = re.match(r"      - \{(.*)\}", line)
        if m and cur is not None:
            f = dict(re.findall(r"(\w+):\s*([^,]+)", m.group(1)))
            cur[3].append((int(f["start"], 16), f.get("type", "").strip(),
                           int(f["vram"], 16) if "vram" in f else None))
    return [tuple(x) for x in segs if x[1] is not None]


def segments(yaml):
    """[(name, start, vram)] of the top-level segments of the split (conker.us.yaml), in order."""
    return [(n, s, v) for n, s, v, _ in split_layout(Path(yaml).read_text()) if n is not None]


def extracted_subsegments(layout):
    """[(vram, end vram, segment, start, section)] of the subsegments that the matching build takes from the
    ROM as they are. A subsegment ends where the next entry of its segment starts (a .bss entry starts where
    the data ends), or where the next segment starts."""
    out = []
    for i, (sname, sstart, svram, subs) in enumerate(layout):
        if svram is None:
            continue
        nxt = layout[i + 1][1] if i + 1 < len(layout) else None
        for start, kind, _ in subs:
            if kind not in EXTRACTED:
                continue
            ends = [s for s, _, _ in subs if s > start] + ([nxt] if nxt is not None else [])
            if not ends:
                continue
            out.append((svram + start - sstart, svram + min(ends) - sstart, sname, start, EXTRACTED[kind]))
    return out


def strip_comments(text):
    return re.sub(r"//[^\n]*", "", re.sub(r"/\*.*?\*/", "", text, flags=re.S))


def symbol_addresses(path):
    """{name: address} of a symbol file (`name = 0x80084930; // comment`)."""
    out = {}
    for line in Path(path).read_text().splitlines():
        m = re.match(r"\s*(\w+)\s*=\s*(0x[0-9A-Fa-f]+)\s*;", line)
        if m:
            out.setdefault(m.group(1), int(m.group(2), 16))
    return out


def find_objects(names, files):
    """{name: (rom, vram, size, file, section)} for each name that a data label of one of the .s files defines.
    The files of other versions (_debug, _eu, _ects) are skipped."""
    want, objs = set(names), {}
    for f in files:
        if f.suffix != ".s" or VERSION_SUFFIX.search(f.name):
            continue
        cur, section = None, None
        for line in f.read_text(errors="replace").splitlines():
            m = re.match(r"\s*(?:glabel|dlabel)\s+(\w+)", line)
            ms = re.match(r"\s*\.section\s+([^\s,]+)", line)
            if ms:
                section = ms.group(1)
            if m or re.match(r"\s*(?:enddlabel|\.section)\b", line):
                cur = m.group(1) if m and m.group(1) in want and m.group(1) not in objs else None
                if cur:
                    objs[cur] = [None, None, 0, str(f), section]
                continue
            if cur:
                v = VALUE.match(line)
                if v:
                    o = objs[cur]
                    if o[0] is None:
                        o[0], o[1] = int(v.group(1), 16), int(v.group(2), 16)
                    o[2] += value_size(v.group(3), v.group(4))
    return {n: tuple(o) for n, o in objs.items()}


def asm_addresses(files):
    """The N64 addresses of the labels of the .s files: each label's first value."""
    out = set()
    for f in files:
        if f.suffix != ".s" or VERSION_SUFFIX.search(f.name):
            continue
        label = False
        for line in f.read_text(errors="replace").splitlines():
            if re.match(r"\s*(?:glabel|dlabel)\s+\w+", line):
                label = True
                continue
            v = VALUE.match(line) if label else None
            if v:
                out.add(int(v.group(2), 16))
                label = False
    return out


def find_declarations(names, files):
    """{name: (base type, pointer stars, array suffix)} from the extern declarations of the C files."""
    want, decl = set(names), {}
    for f in files:
        if f.suffix not in (".c", ".h"):
            continue
        text = strip_comments(f.read_text(errors="replace"))
        for m in re.finditer(r"\bextern\s+([^;{}()]*);", text):
            mm = re.match(r"((?:(?:const|volatile|unsigned|signed|struct|union|long)\s+)*[A-Za-z_]\w*)\s*(.*)$",
                          m.group(1).strip(), re.S)
            if not mm:
                continue
            base = re.sub(r"\b(const|volatile)\s+", "", mm.group(1)).strip()
            for d in re.split(r",(?![^\[]*\])", mm.group(2)):
                dm = re.match(r"^(\**)\s*(?:const\s+)?(\w+)\s*((?:\[[^\]]*\])*)\s*$", d.strip())
                if dm and dm.group(2) in want:
                    decl.setdefault(dm.group(2), (base, dm.group(1), dm.group(3)))
    return decl


def address_names(files):
    """The N64 addresses that the `D_` names of the C files give (`D_8009E470`), outside comments."""
    out = set()
    for f in files:
        if f.suffix in (".c", ".h"):
            out |= {int(a, 16) for a in re.findall(r"\bD_([0-9A-F]{8})\b", strip_comments(f.read_text(errors="replace")))}
    return out


def declared_size(width, array):
    """The size that a declaration gives (width bytes for each element), or None when its type is not complete:
    an array with no bound, or with a bound that is not a number."""
    n = 1
    for b in re.findall(r"\[([^\]]*)\]", array):
        if not re.fullmatch(r"\s*(0x[0-9A-Fa-f]+|\d+)\s*", b):
            return None
        n *= int(b, 0)
    return width * n


def classify(names, conker, files=None):
    """Splits the data symbols into ROM data objects and the rest.

    Returns (loadable, notes, gamedata): loadable is a list of (name, offset, vram, size, type, width, pointer,
    source, readonly, size source); type is a struct name for the generic converter or "" for a scalar of width
    bytes; source is 0 (offset is a ROM offset) or 1 (offset is in the unpacked game_data segment); the size
    source is "declared" (the declared type is complete), "asm" (a hand-written .s file gives the values) or
    "extent" (up to the next known address). notes maps each other name to the reason it stays a trap stub.
    gamedata is (vram, size) of the unpacked game_data segment. files are the files under conker that the module
    may read (default: those that git does not ignore)."""
    conker = Path(conker)
    files = tracked_files(conker) if files is None else [Path(f) for f in files]
    have = set(files)
    yaml, symfile = conker / "conker.us.yaml", conker / "symbol_addrs.us.txt"
    layout = split_layout(yaml.read_text()) if yaml in have else []
    segs = [(n, s, v) for n, s, v, _ in layout if n is not None]
    gamedata = (0, 0)
    for i, (sname, start, svram, _) in enumerate(layout):
        if sname == "game_data" and i + 1 < len(layout):
            gamedata = (svram, layout[i + 1][1] - start)
    subs = extracted_subsegments(layout)
    symaddr = symbol_addresses(symfile) if symfile in have else {}
    src = [f for f in files if f.is_relative_to(conker / "src") or f.is_relative_to(conker / "include")]
    asm = [f for f in files if f.is_relative_to(conker / "src")]
    objs = find_objects(names, asm)
    decls = find_declarations(names, src)
    known = sorted(set(symaddr.values()) | address_names(src) | asm_addresses(asm) | {s[0] for s in subs})
    loadable, notes = [], {}
    for n in names:
        if n in objs:   # a label of a hand-written .s file: the file gives the values
            rom, vram, size, _, section = objs[n]
            how = "asm"
            if rom is None or size == 0:
                notes[n] = "its .s file gives no ROM offset (hand-written data, or code)"
                continue
            seg = [x for x in segs if x[1] <= rom][-1:]
            if not seg or seg[0][0] not in SOURCES or seg[0][2] is None:
                notes[n] = "its segment is not one that the port loads (init_data, game_data)"
                continue
            sname, sstart, svram = seg[0]
        else:
            m = re.fullmatch(r"D_([0-9A-F]{8})", n)
            vram = symaddr.get(n, int(m.group(1), 16) if m else None)
            if vram is None:
                notes[n] = "no address: symbol_addrs.us.txt does not list it, and its name holds none"
                continue
            sub = [x for x in subs if x[0] <= vram < x[1]]
            if not sub:
                notes[n] = "0x%08X is not in a subsegment that the split takes from the ROM (data, rodata)" % vram
                continue
            svram_sub, end, sname, sstart_sub, section = sub[0]
            if sname not in SOURCES:
                notes[n] = "its segment is not one that the port loads (init_data, game_data)"
                continue
            sstart, svram = next((s, v) for x, s, v in segs if x == sname)
            rom = vram - svram + sstart
            i = bisect.bisect_right(known, vram)
            size, how = min(known[i] if i < len(known) else end, end) - vram, "extent"
        if not RAM_BASE <= vram < RAM_END or vram + size > RAM_END:
            notes[n] = "its N64 address 0x%08X is outside the RAM at 0x80000000" % vram
            continue
        if n not in decls:
            notes[n] = "no extern declaration gives its type"
            continue
        base, stars, array = decls[n]
        if stars or base in POINTER_TYPEDEFS:
            t = ("", 4, 1)
        elif base in SCALARS:
            t = ("", SCALARS[base], 0)
        else:
            t = (re.sub(r"^(struct|union)\s+", "", base), 0, 0)
        whole = declared_size(t[1], array) if t[1] else None
        if how == "extent" and whole is not None:
            if whole > size:
                notes[n] = "its declared size 0x%X is larger than the 0x%X bytes up to the next known address" % (
                    whole, size)
                continue
            size, how = whole, "declared"
        if t[1] and size % t[1]:
            notes[n] = "its size 0x%X is not a whole number of %d-byte values" % (size, t[1])
            continue
        off = rom if SOURCES[sname] == 0 else vram - svram
        ro = 1 if section == ".rodata" else 0
        loadable.append((n, off, vram, size) + t + (SOURCES[sname], ro, how))
    return loadable, notes, gamedata


def write(outdir, loadable, gamedata=(0, 0)):
    """romdata_tab.c: the table that port/src/data/romdata.c loads."""
    c = ["/* Written by port/tools/genstubs.py (port/tools/romdata.py). Do not edit. */",
         '#include "port/romdata.h"', "", "const PortRomData port_romData[] = {"]
    c += [f'    {{"{n}", 0x{rom:X}, 0x{vram:08X}, 0x{size:X}, "{t}", {w}, {p}, {src}, {ro}}},'
          for n, rom, vram, size, t, w, p, src, ro, _ in loadable] or ['    {"", 0, 0, 0, "", 0, 0, 0, 0},']
    c += ["};", f"const unsigned port_romDataCount = {len(loadable)};",
          "/* The unpacked game_data segment (conker.us.yaml): its N64 address and its size. */",
          f"const unsigned port_gameDataVram = 0x{gamedata[0]:08X};", f"const unsigned port_gameDataSize = 0x{gamedata[1]:X};", ""]
    (Path(outdir) / "romdata_tab.c").write_text("\n".join(c))
