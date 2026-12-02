#!/usr/bin/env python3
"""listcheck.py — the ratchet of the other versions: shared code never goes back to asm.

    listcheck.py BASE_CODE_DIR CODE_DIR
    listcheck.py --bodies CODE_DIR

BASE_CODE_DIR is conker/ of the base branch (CI: the trusted checkout), CODE_DIR is conker/ of the change.
For each other version v (a conker/conker.<v>.yaml with a conker/unmatched.<v>.txt), it reads both trees'
yaml and list, without a build:

- the shared objects of v: the code entries (`c`, `hasm`) whose name is not in unmatched.<v>.txt, with
  their code bytes (from the entry's start to the next entry of any type, or to the segment's end);
- the change fails if an object that is shared in the base is not shared in the change, if one shrinks,
  if the shared code bytes of v go down, or if the list gains a name that the base list does not have.

A file that tools/mvfile.py renamed keeps its place only as a real move: the US yaml (conker.us.yaml) has
the new name at the old name's start, the old name is gone from the US yaml and from conker/src, and the
new source file exists. A file split or merge (ACCOUNTING.md, "File boundaries") moves code between
objects: an object may shrink or go only when every byte of its base code range is in the change's shared
objects, and by address every byte of the base's c (hasm) code stays c (hasm) code whatever the objects'
sizes (the only way between the two is the US yaml's own change of an object's type); a function line may move to an object whose range takes some of the
listing object's code (only for a function that the base lists), a new object that takes code only from objects that the base lists whole may
be listed (whole or by function: all of that code was the ROM's asm), and an OBJECT:.data line may be added
only for an object that takes some of the code that the base took from the ROM's asm (a listed function or
a whole object) out of an object whose data the base took from the ROM. tools/test_listcheck.py has the cases. Any other
disappearance counts as a loss. A version whose list is new in the
change is not compared (it starts its ratchet); a list or yaml that the base has may not be deleted, and
each code segment (init, game, debugger) keeps its code bytes: one `type: code` segment each, every key
once (YAML keeps the last of two equal keys). A c entry may become hasm (or back) only where the US
yaml makes the same change, with one exception: code that the base lists by function (OBJECT:FUNCTION, the
ROM's asm inside a shared C object) may become a hasm entry of the version's own file: exactly `<path>_<v>`
for a code entry <path> of the US yaml, not itself in the US yaml, with a regular src/<path>_<v>.s that has no
symlink on its path (own_file), since listed asm turned proven hasm is progress. Only the
bytes of the base's listed functions, by the base's function starts, may go that way: shared C (not listed
in the base), another version's file, or a range listed only in another version's list stays a loss. When such
a file takes the head of a C object whose first function the base lists, that function starts at the file's
end in the change: the base's function start moves there, for the checks that read function starts from the base
(split_moves: one base function in front of the file's end, which the change's symbol_addrs gives that address;
the debug entry stub entrypoint_debug.s, 0x10001000..0x10001050 of bootmain, moves boot_entry to 0x10001050). The yamls are read line by line in the strict forms that they use: any other
line in a segment list fails (it could mean something else to splat's YAML loader). There is no limit to raise: shared code that has to go
back to asm needs the maintainer (CONTRIBUTING.md, "Versions").

Hand-written bytes that are data: a row of tools/listcheck_reclass.tsv (the trusted copy, beside this script;
version, rom_start, rom_end, from, to, reason) lets a range of a base hasm entry (`from`) leave the code when the
change puts it in the named entry `OBJECT:.SECTION` of the version's yaml (a .data entry that now starts there)
and no code entry of the change has it. The range then counts as data, not as lost code: the segment's code
bytes, `from`'s bytes and the shared code bytes go down by its size. The build (its ROM checksum) proves the
bytes. A row whose bytes are that data in the base already (after its change landed) changes nothing, and so does
a row whose bytes are still `from`'s hasm in the base and in the change (the row landed before its change). Any
other row fails; a range without a row fails as before.

Listed function bodies (also alone, on one tree: --bodies CODE_DIR, which reads CODE_DIR/include/version.h;
the comparison reads the base's): a function that conker/unmatched.<v>.txt lists (OBJECT:FUNCTION) is that
ROM's asm in v's build, so its C body holds no code for v only, which no build would compile or check. A
version conditional that starts inside the body fails when v reads a branch of it that US does not: an #if
or #elif that is true for v only (`#if VERSION < VERSION_US`, `<= VERSION_DEBUG`, `== VERSION_DEBUG`), or an
#else that only v reaches (`#if VERSION >= VERSION_US ... #else`). These pass: a guard that is false for v
and has no #else, which only hides US code or names that v's headers lack (`#if VERSION >= VERSION_US`, an
EU-only #if); a branch that v and US both read (the #else of `#if VERSION == VERSION_EU`, US code that the
EU build checks); and a conditional around the definition's head (a declaration, not the body). But v's own
code under such a head conditional fails too, line by line: a whole second definition for v, or statements
before the head conditional's #endif (the brace line's text after the brace too). A conditional in the body
tests only VERSION, the VERSION_<V> names of include/version.h and integers (no #ifdef, no other macro: a
name could hide a version test), and no directive in the file has a comment that runs past its line or a
continuation inside its word (a directive is read by its lines).
The function's v form goes into C when its line is removed. BODY_VERSIONS names the lists that are read (debug).

Plain Python with no third-party module: CI runs it from the base branch, outside the toolchain image.
"""
import bisect
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # unmatched.py next to this script (CI: the trusted one)
import unmatched  # noqa: E402  (plain Python, like this script)

HEX = r"0x[0-9A-Fa-f]+"
# The only line forms that the segment list of a yaml may have (after a trailing comment is cut off). The
# yaml is read line by line, so any other form, which YAML could read in another way (a string that spans
# lines, a flow mapping with more keys), fails instead of being skipped.
FORMS = [
    ("segment", re.compile(r"^  - name:\s+(\w+)$")),
    ("end", re.compile(rf"^  - \[({HEX})\]$")),
    ("start", re.compile(rf"^    (start):\s+({HEX})$")),
    ("key", re.compile(r"^    (type):\s+(code|bin|header)$")),
    ("key", re.compile(rf"^    (vram):\s+({HEX})$")),
    ("key", re.compile(r"^    (vram_symbol):\s+(\([\w +]+\))$")),
    ("key", re.compile(r"^    (subalign|align):\s+(\d+)$")),
    ("key", re.compile(rf"^    (bss_size):\s+({HEX})$")),
    ("key", re.compile(r"^    (subsegments):()$")),
    ("entry", re.compile(rf"^      - \[({HEX}), (c|hasm|asm|\.data|\.rodata|data|rodata|bss)(?:, (\w+(?:/\w+)*))?\]$")),
    ("entry", re.compile(rf"^      - \{{start: ({HEX}), type: (\.bss|bss), vram: {HEX}, name: (\w+(?:/\w+)*)\}}$")),
    ("entry", re.compile(rf"^      - \{{start: ({HEX}), type: (\.data), name: (\w+(?:/\w+)*), linker_section_order: \.rodata\}}$")),
]
CODE_SEGS = ("init", "game", "debugger")


def read(path):
    if path.is_symlink():
        sys.exit(f"{path}: a symlink, refusing")
    return path.read_text()


def names(text):
    return [n for n in (l.split("#", 1)[0].strip() for l in text.splitlines()) if n]


def segments(text, label):
    """[(segment name, start, [(start, type, name)])] and the end of the bin. Fails on any line of the
    segment list that is not one of FORMS."""
    lines = text.splitlines()
    tops = [i for i, l in enumerate(lines) if l == "segments:"]
    if len(tops) != 1:
        sys.exit(f"{label}: needs exactly one 'segments:' line")
    segs, end, cur = [], None, None
    for k, line in enumerate(lines[tops[0] + 1:], tops[0] + 2):
        body = line
        if "#" in line:
            i = line.index("#")
            if i and not line[i - 1].isspace():
                sys.exit(f"{label}:{k}: a '#' that is not a comment")
            body = line[:i]
        body = body.rstrip()
        if not body:
            continue
        kind = m = None
        for kind, rx in FORMS:
            m = rx.match(body)
            if m:
                break
        if not m:
            sys.exit(f"{label}:{k}: not a known segment-list form: {line.strip()[:80]}")
        if kind == "segment":
            if end is not None:
                sys.exit(f"{label}:{k}: a segment after the end marker")
            cur = [m.group(1), None, [], {}]
            segs.append(cur)
        elif kind == "end":
            end, cur = int(m.group(1), 16), None
        elif cur is None:
            sys.exit(f"{label}:{k}: outside a segment")
        elif kind in ("start", "key"):
            if m.group(1) in cur[3]:  # YAML keeps the last of two equal keys: splat would see another segment
                sys.exit(f"{label}:{k}: a second '{m.group(1)}' in segment {cur[0]}")
            cur[3][m.group(1)] = m.group(2)
            if kind == "start":
                cur[1] = int(m.group(2), 16)
        elif kind == "entry":
            a, typ, n = int(m.group(1), 16), m.group(2), m.group(3)
            prev = [x[0] for x in cur[2] if x[1] not in ("bss", ".bss")]
            if typ not in ("bss", ".bss") and prev and a < prev[-1]:
                sys.exit(f"{label}:{k}: entries out of order")
            cur[2].append((a, typ, n))
    if end is None:
        sys.exit(f"{label}: no end marker")
    seen = [x[0] for x in segs]
    for name in CODE_SEGS:
        if seen.count(name) != 1 or next(x for x in segs if x[0] == name)[3].get("type") != "code":
            sys.exit(f"{label}: needs exactly one segment {name} of type code")
    return [x[:3] for x in segs], end


def code_bytes(text, label):
    """{code segment: its code bytes}: from the segment's start to its first data entry (or its end)."""
    segs, end = segments(text, label)
    starts = sorted(s[1] for s in segs if s[1] is not None) + [end]
    out = {}
    for name, start, subs in segs:
        if name in CODE_SEGS:
            nxt = min([x for x in starts if x > start] or [start])
            out[name] = min([a for a, typ, _ in subs if typ not in ("c", "hasm", "asm")] + [nxt]) - start
    return out


def code_entries(text, label):
    """{name: (start, code bytes, type)} of the named code entries (c, hasm, asm) of a yaml: each one ends
    where the next entry of any type, or the segment, starts."""
    segs, end = segments(text, label)
    starts = sorted(s[1] for s in segs if s[1] is not None) + [end]
    out = {}
    for name, start, subs in segs:
        if name not in CODE_SEGS or start is None:
            continue
        nxt = min([x for x in starts if x > start] or [start])
        subs = [x for x in subs if x[1] not in ("bss", ".bss")]
        for i, (a, typ, n) in enumerate(subs):
            b = subs[i + 1][0] if i + 1 < len(subs) else nxt
            if typ in ("c", "hasm", "asm") and n:
                if n in out:
                    sys.exit(f"{label}: {n} has two code entries")
                out[n] = (a, b - a, typ)
    return out


def shared(code, listed):
    return {n: (size, typ) for n, (_, size, typ) in code.items() if typ in ("c", "hasm") and n not in listed}


# tools/listcheck_reclass.tsv (the trusted copy beside this script): ranges of hand-written "code" that a change
# proves to be an object's data. Columns: version, rom_start, rom_end (hex, end exclusive), from (the hasm entry
# of the base that held the bytes), to (OBJECT:SECTION, the entry that holds them in the change), reason.
RECLASS = Path(__file__).resolve().parent / "listcheck_reclass.tsv"
RECLASS_COLS = ["version", "rom_start", "rom_end", "from", "to", "reason"]


def reclass_rows(path=None):
    """[(version, start, end, from, to object, to section, reason)] of a listcheck_reclass.tsv (none if absent).
    A row that is not in the column form stops the check."""
    path = path or RECLASS
    if not path.exists():
        return []
    rows = []
    lines = read(path).splitlines()
    if not lines or lines[0].split("\t") != RECLASS_COLS:
        sys.exit(f"{path.name}: the first line must be the header {chr(9).join(RECLASS_COLS)!r}")
    for k, line in enumerate(lines[1:], 2):
        if not line.strip() or line.startswith("#"):
            continue
        f = line.split("\t")
        if len(f) != 6 or not all(f) or not re.fullmatch(HEX, f[1]) or not re.fullmatch(HEX, f[2]) \
                or f[4].count(":") != 1 or not f[4].split(":")[1].startswith("."):
            sys.exit(f"{path.name}:{k}: not version, 0xSTART, 0xEND, hasm object, OBJECT:.SECTION, reason")
        lo, hi = int(f[1], 16), int(f[2], 16)
        if lo >= hi:
            sys.exit(f"{path.name}:{k}: an empty range")
        obj, sec = f[4].split(":")
        rows.append((f[0], lo, hi, f[3], obj, sec, f[5]))
    return rows


def seg_entries(text, label):
    """[(start, end, type, name)] of every non-.bss entry of the code segments of a yaml: each one ends where the
    next entry of any type, or the segment, starts."""
    segs, end = segments(text, label)
    starts = sorted(s[1] for s in segs if s[1] is not None) + [end]
    out = []
    for name, start, subs in segs:
        if name not in CODE_SEGS or start is None:
            continue
        nxt = min([x for x in starts if x > start] or [start])
        subs = [x for x in subs if x[1] not in ("bss", ".bss")]
        for i, (a, typ, n) in enumerate(subs):
            out.append((a, subs[i + 1][0] if i + 1 < len(subs) else nxt, typ, n))
    return out


def reclassed(ver, rows, b_code, base_text, head_text, bad):
    """The merged ranges of the version's rows of listcheck_reclass.tsv that hold: in the base the bytes are hasm
    code of the row's `from` entry, in the change no code entry has them and the row's OBJECT:SECTION entry holds
    them. Two kinds of row are a no-op (they pass and move nothing): a row whose bytes are that data (and no code)
    in the base and in the change already (the row stays after its change lands), and a row whose bytes are hasm
    code of `from` in the base and in the change (the row lands before its change, as on master, where a push is
    its own base). Any other row is a failure (and moves nothing)."""
    out = []
    h_ents = seg_entries(head_text, "conker.yaml")
    b_ents = seg_entries(base_text, "base conker.yaml")
    holds = lambda ents: (not any(t in ("c", "hasm", "asm") and s < hi and lo < e for s, e, t, _ in ents)
                          and any(t == sec and n == obj and s <= lo and hi <= e for s, e, t, n in ents))
    for v, lo, hi, frm, obj, sec, _ in rows:
        if v != ver:
            continue
        what = f"{ver}: listcheck_reclass.tsv 0x{lo:X}-0x{hi:X}"
        if holds(b_ents) and holds(h_ents):
            continue   # the base has the row's change already: data on both sides, nothing to count
        pending = lambda ents: any(t == "hasm" and n == frm and s <= lo and hi <= e for s, e, t, n in ents)
        if pending(b_ents) and pending(h_ents):
            continue   # the row is ahead of its change: `from`'s hasm on both sides, nothing to count
        a, size, typ = b_code.get(frm, (0, 0, None))
        if typ != "hasm" or not (a <= lo and hi <= a + size):
            bad.append(f"{what}: not hasm code of {frm} in the base")
            continue
        if any(t in ("c", "hasm", "asm") and s < hi and lo < e for s, e, t, _ in h_ents):
            bad.append(f"{what}: still code in the change")
            continue
        if not any(t == sec and n == obj and s <= lo and hi <= e for s, e, t, n in h_ents):
            bad.append(f"{what}: not in the {sec} entry of {obj} in the change")
            continue
        out.append((lo, hi))
    return merged(out)


def seg_of(text, label, addr):
    """The code segment whose ROM range holds addr."""
    segs, end = segments(text, label)
    starts = sorted(s[1] for s in segs if s[1] is not None) + [end]
    for name, start, _ in segs:
        if name in CODE_SEGS and start is not None and start <= addr < min([x for x in starts if x > start] or [start]):
            return name
    return None


def moves(base, head):
    """{old: new} for the files that were really moved: the US yaml has the new name at the old one's
    start, the old name is gone from the US yaml and the source tree, and the new source exists.
    Also the two US yamls' code entries."""
    bu = code_entries(read(base / "conker.us.yaml"), "base conker.us.yaml")
    hu = code_entries(read(head / "conker.us.yaml"), "conker.us.yaml")
    at = {a: n for n, (a, _, _) in hu.items()}
    out = {}
    for old, (a, _, _) in bu.items():
        new = at.get(a)
        if old in hu or not new or new in bu:
            continue
        gone = not any((head / "src" / f"{old}{x}").exists() for x in (".c", ".s"))
        there = any((head / "src" / f"{new}{x}").exists() for x in (".c", ".s"))
        if gone and there:
            out[old] = new
    # a version's own hand-written file (src/<path>_<v>.s) that moved with its US file
    for old, new in list(out.items()):
        for p in (head / "src").glob(f"{new}_*.s"):
            v = p.name[len(Path(new).name) + 1:-2]
            if re.fullmatch(r"[a-z]+", v) and not (head / "src" / f"{old}_{v}.s").exists():
                out[f"{old}_{v}"] = f"{new}_{v}"
    return out, bu, hu


# The only line forms of another version's symbol_addrs.<v>.txt (CONTRIBUTING.md, "Versions"): a name and its
# address, a function's with `// type:func`. splat's other attributes (size:, ignore:, ...) would change where
# splat cuts the functions, which the checks read: they are not allowed. A version-tagged data name
# (D_<v>_<addr>) is never a function.
SYM_LINE = re.compile(r"^([A-Za-z_]\w*)\s*=\s*0x([0-9A-Fa-f]{1,8});(\s*//\s*type:func)?\s*$")


def symbol_lines(path, ver, bad=None):
    """{name: (address, is a function)} of symbol_addrs.<ver>.txt. With bad (the change's file), every line that
    is not a comment, a blank or one of the two forms, a name twice, or a D_<tag>_ function is a failure."""
    out = {}
    if not path.exists():
        return out
    for k, line in enumerate(read(path).splitlines(), 1):
        s = line.strip()
        if not s or s.startswith("//"):
            continue
        m = SYM_LINE.match(s)
        if not m:
            if bad is not None:
                bad.append(f"{ver}: {path.name}:{k}: not `NAME = 0xADDR;` or `NAME = 0xADDR; // type:func`: {s[:80]}")
            continue
        name, addr, func = m.group(1), int(m.group(2), 16), bool(m.group(3))
        if bad is not None and func and re.match(r"D_[a-z]+_", name):
            bad.append(f"{ver}: {path.name}:{k}: {name} is a data name, not a function")
        if bad is not None and name in out:
            bad.append(f"{ver}: {path.name}:{k}: {name} twice")
        out[name] = (addr, func)
    return out


def func_addrs(tree, ver):
    """{name: address} of the functions of symbol_addrs.<ver>.txt in a tree ({} without the file)."""
    return {n: a for n, (a, f) in symbol_lines(tree / f"symbol_addrs.{ver}.txt", ver).items() if f}


def func_renames(base, head, ver):
    """{old: new} for the functions that were really renamed (tools/rename.py): the base's symbol_addrs has the
    old name at an address where the change's has the new one, and the change's has the old name nowhere."""
    b, h = func_addrs(base, ver), func_addrs(head, ver)
    at = {}
    for n, a in h.items():
        at.setdefault(a, []).append(n)
    out = {}
    for n, a in b.items():
        new = [x for x in at.get(a, []) if x not in b]
        if n not in h and len(new) == 1:
            out[n] = new[0]
    return out


def split_moves(base, head, ver):
    """{base address: change address} of the function starts that a version's own hand-written split moves
    (owner rule, 2026-12-02). The change's yaml has a new hasm entry `<path>_<ver>` (own_file) at the start of a
    C object o of the base, and o starts again where that entry ends (address E). The base's symbol_addrs has
    one function f at o's start and no other function start up to E, the base's list has the line o:f (the
    ROM's asm in the base), the base's o runs on after E, and the change's symbol_addrs puts f at E. Then f starts at E in the change: the split took the code in front of it
    (the debug entry stub: entrypoint_debug.s takes 0x10001000..0x10001050 of bootmain, whose boot_entry starts
    at 0x10001050). The checks that read function starts from the base's symbol_addrs read f at E."""
    bp, hp = base / f"conker.{ver}.yaml", head / f"conker.{ver}.yaml"
    if not bp.exists() or not hp.exists() or not (head / "conker.us.yaml").exists():
        return {}
    b_code = code_entries(read(bp), f"base {bp.name}")
    hu = code_entries(read(head / "conker.us.yaml"), "conker.us.yaml")
    b_ents = {}   # vram -> (type, name, end) of the base's code entries
    for _, _, hi, ents in code_layout(base, ver):
        for i, (v, typ, n) in enumerate(ents):
            b_ents[v] = (typ, n, ents[i + 1][0] if i + 1 < len(ents) else hi)
    b_f, h_f = func_addrs(base, ver), func_addrs(head, ver)
    bl = base / f"unmatched.{ver}.txt"
    try:
        b_listed = unmatched.parse(read(bl), f"base {bl.name}")[1] if bl.exists() else {}
    except unmatched.ListError:
        return {}   # the base list's own checks report it
    out = {}
    for _, _, hi, ents in code_layout(head, ver):
        for i, (v, typ, n) in enumerate(ents):
            if typ != "hasm" or not n or n in b_code or not own_file(head, n, ver, hu) or i + 1 >= len(ents):
                continue
            e, typ2, o = ents[i + 1]
            b_typ, b_o, b_end = b_ents.get(v, (None, None, None))
            if typ2 != "c" or not o or b_typ != "c" or b_o != o or e >= b_end:
                continue
            at_v = [f for f, a in b_f.items() if a == v]
            if len(at_v) != 1 or any(v < a <= e for a in b_f.values()) or h_f.get(at_v[0]) != e \
                    or at_v[0] not in b_listed.get(o, ()):
                continue
            out[v] = e
    return out


def listed_bytes(tree, ver, code, funcs, bad, label, addrs, rename=None):
    """{(object, function): code bytes} of the listed functions of a tree's yaml and list: from the function's
    address to the next function or the object's end, by `addrs` ({name: address}: the BASE branch's
    functions, so that a change's symbol file cannot make a listed function seem smaller; rename maps a
    change's new name to its base name), or by the address in a func_<ver>_ name."""
    segs, _ = segments(read(tree / f"conker.{ver}.yaml"), f"{label}conker.{ver}.yaml")
    vram = {}
    text = read(tree / f"conker.{ver}.yaml")
    for name, start, _ in segs:   # each code segment's vram - rom
        m = re.search(rf"^  - name:\s+{name}\n(?:    .*\n)*?    vram:\s+(0x[0-9A-Fa-f]+)", text, re.M)
        if m and start is not None:
            vram[name] = int(m.group(1), 16) - start
    addrs = dict(addrs)
    rename = rename or {}
    for fs in funcs.values():
        for f in fs:
            m = re.fullmatch(rf"func_{ver}_([0-9A-F]{{8}})", f)
            if m:
                addrs.setdefault(f, int(m.group(1), 16))
    starts = sorted(set(addrs.values()))
    out = {}
    for o, fs in funcs.items():
        if o not in code:
            bad.append(f"{ver}: {label}unmatched.{ver}.txt lists functions of {o}, which has no code entry")
            continue
        a, size, _ = code[o]
        seg = next((n for n, st, subs in segs if any(x[2] == o and x[1] in ("c", "hasm", "asm") for x in subs)), None)
        lo, hi = a + vram.get(seg, 0), a + size + vram.get(seg, 0)
        for f in fs:
            f0 = rename.get(f, f)
            if f0 not in addrs:
                continue   # a US function that this version does not have: no code here
            if not lo <= addrs[f0] < hi:
                bad.append(f"{ver}: {label}unmatched.{ver}.txt lists {o}:{f}, which the base symbol_addrs.{ver}.txt "
                           "does not put in that object")
                continue
            i = bisect.bisect_right(starts, addrs[f0])
            out[(o, f)] = min(starts[i] if i < len(starts) else hi, hi) - addrs[f0]
    return out


def code_layout(tree, ver):
    """[(segment, code vram start, code vram end, [(vram, type, name)])] of the code segments of a tree's yaml
    (the entries' vram, from the segment's vram and start)."""
    text = read(tree / f"conker.{ver}.yaml")
    segs, _ = segments(text, f"conker.{ver}.yaml")
    sizes = code_bytes(text, f"conker.{ver}.yaml")
    out = []
    for name, start, subs in segs:
        if name not in CODE_SEGS:
            continue
        m = re.search(rf"^  - name:\s+{name}\n(?:    .*\n)*?    vram:\s+(0x[0-9A-Fa-f]+)", text, re.M)
        if not m:
            sys.exit(f"conker.{ver}.yaml: no vram for segment {name}")
        v0 = int(m.group(1), 16)
        ents = [(v0 + a - start, typ, n) for a, typ, n in subs if typ in ("c", "hasm", "asm")]
        out.append((name, v0, v0 + sizes[name], ents))
    return out


def asm_ranges(tree, ver, funcs_addrs, whole, funcs, rename=None):
    """The code address ranges [lo, hi) that are this ROM's asm in a tree: its asm entries (named or not), its
    whole objects, and each listed function from its address in funcs_addrs (or its func_<ver>_ name) to the
    next function start there or its object's end. Merged and sorted."""
    rename = rename or {}
    addrs = dict(funcs_addrs)
    starts = sorted(set(addrs.values()) | {int(m.group(1), 16) for fs in funcs.values() for f in fs
                                           for m in [re.fullmatch(rf"func_{ver}_([0-9A-F]{{8}})", f)] if m})
    out = []
    for seg, lo, hi, ents in code_layout(tree, ver):
        for i, (v, typ, n) in enumerate(ents):
            end = ents[i + 1][0] if i + 1 < len(ents) else hi
            if typ == "asm" or n in whole:
                out.append((v, end))
            elif n in funcs:
                for f in funcs[n]:
                    m = re.fullmatch(rf"func_{ver}_([0-9A-F]{{8}})", f)
                    a = int(m.group(1), 16) if m else addrs.get(rename.get(f, f))
                    if a is None or not v <= a < end:
                        continue
                    k = bisect.bisect_right(starts, a)
                    out.append((a, min(starts[k] if k < len(starts) else end, end)))
    out.sort()
    merged = []
    for lo, hi in out:
        if merged and lo <= merged[-1][1]:
            merged[-1] = (merged[-1][0], max(merged[-1][1], hi))
        else:
            merged.append((lo, hi))
    return merged


def listed_function_rom(tree, ver, funcs_addrs, funcs, code):
    """The ROM ranges [lo, hi) of the listed functions of a tree (OBJECT:FUNCTION lines, not whole objects or
    asm entries), as asm_ranges cuts them, from vram to ROM by each segment's named entries in `code`."""
    out = []
    starts = sorted(set(funcs_addrs.values()) | {int(m.group(1), 16) for fs in funcs.values() for f in fs
                                                 for m in [re.fullmatch(rf"func_{ver}_([0-9A-F]{{8}})", f)] if m})
    for _seg, _lo, hi, ents in code_layout(tree, ver):
        delta = next((code[n][0] - v for v, _, n in ents if n in code), None)
        for i, (v, typ, n) in enumerate(ents):
            if n not in funcs or typ != "c" or delta is None:
                continue
            end = ents[i + 1][0] if i + 1 < len(ents) else hi
            for f in funcs[n]:
                m = re.fullmatch(rf"func_{ver}_([0-9A-F]{{8}})", f)
                a = int(m.group(1), 16) if m else funcs_addrs.get(f)
                if a is None or not v <= a < end:
                    continue
                k = bisect.bisect_right(starts, a)
                out.append((a + delta, min(starts[k] if k < len(starts) else end, end) + delta))
    return merged(out)


def own_file(tree, name, ver, us_code):
    """Whether the code entry `name` is version ver's own hand-written file of a US object: exactly
    `<path>_<ver>` for a code entry <path> of the US yaml (us_code), a name of plain path parts (no empty part,
    no leading /), not itself in the US yaml, and a regular file src/<name>.s under the tree's src/ with no
    symlink on its path."""
    if not re.fullmatch(r"\w+(?:/\w+)*", name) or name in us_code or not name.endswith(f"_{ver}") \
            or name[:-len(f"_{ver}")] not in us_code:
        return False
    src = tree / "src"
    p = src
    for part in f"{name}.s".split("/"):
        if p.is_symlink():
            return False
        p = p / part
    if p.is_symlink() or not p.is_file():
        return False
    return p.resolve().is_relative_to(src.resolve())


def intersect(a, b):
    """The parts of the merged, sorted ranges a that are also in b."""
    return outside(a, outside(a, b))


def merged(ranges):
    out = []
    for lo, hi in sorted(ranges):
        if out and lo <= out[-1][1]:
            out[-1] = (out[-1][0], max(out[-1][1], hi))
        else:
            out.append((lo, hi))
    return out


def overlaps(a, b):
    """Two (start, code bytes) ranges share an address."""
    return a[0] < b[0] + b[1] and b[0] < a[0] + a[1]


def outside(ranges, cover):
    """The parts of ranges that cover (both merged and sorted) does not hold."""
    out = []
    for lo, hi in ranges:
        pos = lo
        for a, b in cover:
            if b <= pos or a >= hi:
                continue
            if a > pos:
                out.append((pos, a))
            pos = max(pos, b)
        if pos < hi:
            out.append((pos, hi))
    return out


DIRECTIVE = re.compile(r"^[ \t]*#[ \t]*(if|ifdef|ifndef|elif|else|endif)\b(.*)$")


# The versions whose function lines --bodies (and the base-against-change check) read. ECTS joins when its
# split lists functions: add "ects" here and give test_listcheck.py its cases (VERSION_ECTS < VERSION_DEBUG, so
# `<= VERSION_DEBUG` and `< VERSION_US` are true for it too).
BODY_VERSIONS = ("debug",)


def body_version_ifs(text, ver, values, where=""):
    """[(function, line, directive)] for the C text: each version conditional that starts inside a function's
    body and of which VERSION_<ver> reads a branch that VERSION_US does not: an #if or #elif that is true for
    the version only (`#if VERSION < VERSION_US`, `== VERSION_DEBUG`), or an #else that only the version
    reaches (`#if VERSION >= VERSION_US ... #else`). A guard that is false for the version and has no #else
    (`#if VERSION >= VERSION_US` around US-only code) passes, and so does a branch that both read (the #else
    of `#if VERSION == VERSION_EU`). Every definition that the version or US compiles is read; a conditional
    around a definition's head is not in the body, but the version's own code under it is: a second
    definition for the version, or statements before the head conditional's #endif (line by line, below). A
    plain #elif in a version chain is read as #else, as devicecheck.py reads it."""
    import devicecheck  # noqa: E402  (next to this script, plain Python)
    both = (values[f"VERSION_{ver.upper()}"], values["VERSION_US"])
    plain = unmatched.blank_comments(text)
    lines = plain.split("\n")
    out = []
    # A comment that runs past the end of a directive's line hides the rest of the directive from a reader
    # that, like this one and devicecheck.py, reads a directive by its lines: `#if VERSION /*` newline
    # `*/ < VERSION_US` would read as `#if VERSION`. Anywhere in the file (it can also be a head's).
    # (On the comment-blanked text: a comment before the # does not hide the directive.)
    for m in unmatched._TOKENS.finditer(text):
        if not m.group(0).startswith("/*") or "\n" not in m.group(0):
            continue
        k = text.count("\n", 0, m.start())   # 0-based line of the comment's start; back over continuations
        while k > 0 and lines[k - 1].rstrip().endswith("\\"):
            k -= 1
        if lines[k].lstrip().startswith("#"):
            out.append((None, k + 1, lines[k].strip()[:60] + " (a comment runs past the directive's line)"))
    # A continuation inside a directive's word (`#i\` newline `f`): the C preprocessor splices it to `#if`, but
    # devicecheck.py's reader (which the head and line checks use) joins lines with a space.
    for k, line in enumerate(lines):
        if re.match(r"\s*#\s*\w*\\\s*$", line):
            out.append((None, k + 1, line.strip()[:60] + " (a continuation splits the directive's word)"))
    defs = {}
    for version in both:
        for name, _st, en, _act, brace in unmatched.functions_in(text, version, values):
            defs[brace] = (name, en)
    spans = []   # the lines of the conditionals reported
    for brace, (name, en) in sorted(defs.items()):
        first, last = plain.count("\n", 0, brace), plain.count("\n", 0, en)   # 0-based lines of { and }
        # per conditional opened in the body: None (not a version test), or [its line, its directive, the
        # branch that the version and US take (-1: none yet), the branch number]
        stack = []
        k = first
        while k <= last:
            j = k
            while lines[j].rstrip().endswith("\\") and j < last:
                j += 1
            # spliced as the C preprocessor splices them: the backslash and newline go, nothing comes between
            m = DIRECTIVE.match("".join(l.rstrip()[:-1] if i < j - k else l for i, l in enumerate(lines[k:j + 1])))
            k, at = j + 1, k + 1
            if not m:
                continue
            word, rest = m.group(1), m.group(2)
            versioned = word in ("if", "elif") and devicecheck.VERSION_TEST.match(word + rest)
            # a test of anything but VERSION, the VERSION_<V> names of version.h and integers (a macro, #ifdef,
            # an unknown VERSION_DBG, which reads as 0) could hide a version test behind a name: in a body it fails
            if word in ("ifdef", "ifndef") or (word in ("if", "elif") and any(
                    ident != "VERSION" and ident not in values for ident in re.findall(r"[A-Za-z_]\w*", rest))):
                item = (name, at, f"#{word}{rest}".strip() + " (tests something other than VERSION)")
                if item not in out:
                    out.append(item)
            if word in ("if", "ifdef", "ifndef"):
                if not versioned:
                    stack.append(None)
                    continue
                take = [0 if devicecheck.version_test(word + rest, word, v, values, f"{where}:{at}") else -1
                        for v in both]
                stack.append([at, f"#{word}{rest}".strip(), take, 0])
            elif word in ("elif", "else") and stack and stack[-1]:
                c = stack[-1]
                c[3] += 1
                for i, v in enumerate(both):
                    if c[2][i] < 0 and (not versioned or
                                        devicecheck.version_test(word + rest, word, v, values, f"{where}:{at}")):
                        c[2][i] = c[3]
            elif word == "endif" and stack:
                c = stack.pop()
                if c and c[2][0] >= 0 and c[2][0] != c[2][1]:
                    spans.append((c[0], at))
                    if (name, c[0], c[1]) not in out:
                        out.append((name, c[0], c[1]))   # once: two definitions (a head under #if) share a body
    # Code that the version reads and US does not, outside those conditionals: a whole second definition
    # for the version (`#if VERSION >= VERSION_US f() {...} #else f() {...} #endif`), or statements between
    # its opening brace and the #endif of a conditional around the head. Line by line, as the preprocessor
    # reads each version: a line after the version's opening brace that it keeps and US blanks.
    _, unread_v, _ = devicecheck.preprocess(plain, both[0], values, where)
    _, unread_us, _ = devicecheck.preprocess(plain, both[1], values, where)
    for name, _st, en, _act, brace in unmatched.functions_in(text, both[0], values):
        first, last = plain.count("\n", 0, brace) + 1, plain.count("\n", 0, en) + 1   # 1-based
        for k in range(first, last + 1):
            line = lines[k - 1]
            if k == first:   # the brace line: only what follows the opening brace is the body
                line = line[brace - (plain.rfind("\n", 0, brace) + 1) + 1:]
            line = line.strip()
            if (k in unread_us and k not in unread_v and line and not line.startswith("#")
                    and not any(a <= k <= b for a, b in spans)):
                out.append((name, k, f"{line[:60]} (read by {ver} only, under no #if in the body)"))
                break
    return out


def listed_bodies(code_dir, values=None):
    """['<v>: OBJECT:FUNCTION: src/...c:N: #if ...'] for every function line of the lists of BODY_VERSIONS whose
    C body has a version conditional that the version reads a branch of (see the module docstring). values:
    the VERSION_<V> values (CI: the base branch's include/version.h), else code_dir's."""
    import devicecheck  # noqa: E402
    if values is None:
        values = devicecheck.version_values(code_dir)
    bad = []
    for ver in BODY_VERSIONS:
        lp = code_dir / f"unmatched.{ver}.txt"
        if not lp.exists():
            continue
        if f"VERSION_{ver.upper()}" not in values:
            bad.append(f"{ver}: include/version.h has no VERSION_{ver.upper()}")
            continue
        try:
            _, funcs, _ = unmatched.parse(read(lp), lp.name)
        except unmatched.ListError as e:
            bad.append(f"{ver}: {e}")
            continue
        for obj, fs in sorted(funcs.items()):
            src = code_dir / "src" / f"{obj}.c"
            if not src.is_file() or src.is_symlink():
                bad.append(f"{ver}: {obj} has function lines but no C file src/{obj}.c")
                continue
            try:
                hits = body_version_ifs(src.read_text(encoding="latin-1"), ver, values, f"src/{obj}.c")
            except unmatched.ListError as e:
                bad.append(f"{ver}: src/{obj}.c: {e}")
                continue
            for name, line, directive in hits:
                if name is None:   # the whole file's
                    bad.append(f"{ver}: {obj}: src/{obj}.c:{line}: {directive}")
                elif name in fs:
                    bad.append(f"{ver}: {obj}:{name}: src/{obj}.c:{line}: {directive}")
    return bad


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--bodies":
        bad = listed_bodies(Path(sys.argv[2]))
        if bad:
            print("\n".join(bad))
            sys.exit(f"FAIL: {len(bad)} places in the bodies of listed functions with code that only their version reads")
        print("listcheck.py --bodies: no listed function has code in its body that only its version reads")
        return
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    base, head = Path(sys.argv[1]), Path(sys.argv[2])
    bad = []
    us_moved, bu, hu = moves(base, head)
    rows = reclass_rows()
    vers = sorted({p.name.split(".")[1] for d in (base, head) for p in d.glob("unmatched.*.txt")})
    for ver in vers:
        bl, by = base / f"unmatched.{ver}.txt", base / f"conker.{ver}.yaml"
        lp, hy = head / f"unmatched.{ver}.txt", head / f"conker.{ver}.yaml"
        if not lp.exists() or not hy.exists():
            bad.append(f"{ver}: the change deletes unmatched.{ver}.txt or conker.{ver}.yaml")
            continue
        h_code = code_entries(read(hy), hy.name)
        h_syms = symbol_lines(head / f"symbol_addrs.{ver}.txt", ver, bad)   # strict forms
        # a function start outside the version's code segments is no function (a decoy that keeps a name)
        code_spans = [(lo, hi) for _, lo, hi, _ in code_layout(head, ver)]
        for n, (a, f) in sorted(h_syms.items()):
            if f and not any(lo <= a < hi for lo, hi in code_spans):
                bad.append(f"{ver}: symbol_addrs.{ver}.txt puts the function {n} at 0x{a:08X}, outside the code")
        if not bl.exists() or not by.exists():
            print(f"{ver}: new in this change, not compared")
            continue
        b_code = code_entries(read(by), f"base {by.name}")
        # the code of a version is fixed by its ROM: its segments keep their code bytes
        b_tot, h_tot = code_bytes(read(by), f"base {by.name}"), code_bytes(read(hy), hy.name)
        # hand-written bytes that listcheck_reclass.tsv names as data, where its row holds: not code in the change
        rc = reclassed(ver, rows, b_code, read(by), read(hy), bad)
        for lo, hi in rc:
            sg = seg_of(read(by), f"base {by.name}", lo)
            if sg in b_tot:
                b_tot[sg] -= hi - lo
        if b_tot != h_tot:
            bad.append(f"{ver}: the code segments' bytes change: {h_tot} (base {b_tot})")
        # a move counts in this version only if the new name is new to its yaml too
        moved = {o: n for o, n in us_moved.items() if n not in b_code}
        try:
            bw, bf, bd = unmatched.parse(read(bl), f"base {bl.name}")
            hw, hf, hd = unmatched.parse(read(lp), lp.name)
        except unmatched.ListError as e:
            bad.append(f"{ver}: {e}")
            continue
        mv = lambda o: moved.get(o, o)
        renamed = func_renames(base, head, ver)
        was_whole = {mv(o) for o in bw}
        # a split or merge: the base objects (other than o) whose code range the head object o takes some of
        took = lambda o: {n for n, (a, size, _) in b_code.items() if mv(n) != o and o in h_code
                          and overlaps((a, size), h_code[o][:2])}
        # a split of an object that the base lists whole: a new object that takes code only from objects that
        # the base lists whole may be listed whole (or by function) too, since all of that code was the ROM's asm
        from_whole = lambda o: o not in b_code and bool(took(o)) and all(mv(n) in was_whole for n in took(o))
        for n in hw:
            if n not in was_whole and not from_whole(n):
                bad.append(f"{ver}: unmatched.{ver}.txt adds {n}")
        base_funcs = {(mv(o), renamed.get(f, f)) for o, fs in bf.items() for f in fs}
        for o, fs in hf.items():
            for f in fs:
                if (o, f) not in base_funcs and o not in was_whole and not from_whole(o) and not any(
                        (mv(n), f) in base_funcs for n in took(o)):
                    bad.append(f"{ver}: unmatched.{ver}.txt adds {o}:{f}")
        base_data = {mv(o) for o in bd}
        # a moved .data line needs a split that hands its object some of the code that the base took from the
        # ROM's asm (a listed function or a whole object) of an object whose data the base took from the ROM
        b_asm = asm_ranges(base, ver, func_addrs(base, ver), set(bw), bf)
        b_vram = {}
        for _, _, hi_seg, ents in code_layout(base, ver):
            for i, (v, _, n) in enumerate(ents):
                if n:
                    b_vram[n] = (v, ents[i + 1][0] if i + 1 < len(ents) else hi_seg)
        h_vram = {}
        for _, _, hi_seg, ents in code_layout(head, ver):
            for i, (v, _, n) in enumerate(ents):
                if n:
                    h_vram[n] = (v, ents[i + 1][0] if i + 1 < len(ents) else hi_seg)

        def takes_asm(o):
            if o not in h_vram:
                return False
            lo, hi = h_vram[o]
            for n in took(o):
                if mv(n) not in base_data | was_whole or n not in b_vram:
                    continue
                a, b = max(lo, b_vram[n][0]), min(hi, b_vram[n][1])
                if a < b and outside([(a, b)], b_asm) != [(a, b)]:
                    return True
            return False

        for o in hd:
            if o not in base_data and o not in was_whole and not takes_asm(o):
                bad.append(f"{ver}: unmatched.{ver}.txt adds {o}:.data")
        b_sh = shared(b_code, set(bw))
        h_sh = shared(h_code, set(hw))
        # the code ranges of the change's shared objects of each type: a split or merge keeps every byte of an
        # object in objects of its own type (c code never becomes hand-written asm this way: only as the US yaml
        # does, below)
        h_cover = {t: merged((h_code[n][0], h_code[n][0] + h_code[n][1]) for n in h_sh if h_sh[n][1] == t)
                   for t in ("c", "hasm")}
        # listed asm turned proven hasm: the base's listed function bytes (by its function starts) that a hasm
        # entry of this version's own file holds in the change (`<path>_<v>`, a .s in src/, not in the US yaml)
        own_hasm = merged((a, a + size) for n, (a, size, t) in h_code.items()
                          if t == "hasm" and n in h_sh and own_file(head, n, ver, hu))
        to_hasm = intersect(listed_function_rom(base, ver, func_addrs(base, ver), bf, b_code), own_hasm)
        # the base's code range of each shared object, without the reclassed bytes
        b_rng = {n: outside([(b_code[n][0], b_code[n][0] + size)], rc) for n, (size, _) in b_sh.items()}
        for n, (size, typ) in sorted(b_sh.items()):
            m = moved.get(n, n)
            kept = not outside(outside(b_rng[n], h_cover[typ]), to_hasm if typ == "c" else [])
            if m not in h_sh:
                if not kept:
                    bad.append(f"{ver}: {n} is no longer built from the shared source")
                continue
            if h_sh[m][0] < sum(b - a for a, b in b_rng[n]) and not kept:
                bad.append(f"{ver}: {n} shares {h_sh[m][0]} code bytes, the base {size}")
            if h_sh[m][1] != typ and not (bu.get(n, (0, 0, None))[2] == typ and hu.get(m, (0, 0, None))[2] == h_sh[m][1]):
                bad.append(f"{ver}: {n} changes from {typ} to {h_sh[m][1]}, but the US yaml does not")
        # By address, whatever the objects' sizes: every byte of the base's shared c (and hasm) code stays c (hasm)
        # code in the change. The one way between them is an object whose type the US yaml changes too (above).
        for n, (size, typ) in sorted(b_sh.items()):
            m = moved.get(n, n)
            lost = outside(b_rng[n], h_cover[typ])
            if typ == "c":
                lost = outside(lost, to_hasm)
            if m in h_sh and h_sh[m][1] != typ and bu.get(n, (0, 0, None))[2] == typ \
                    and hu.get(m, (0, 0, None))[2] == h_sh[m][1]:
                lost = outside(lost, [(h_code[m][0], h_code[m][0] + h_code[m][1])])
            for a, b in lost[:3]:
                bad.append(f"{ver}: ROM 0x{a:X}-0x{b:X} of {n} is {typ} code in the base, not in the change")
        # the listed functions of shared objects are not shared code: their sizes, from each tree's names
        b_addrs = func_addrs(base, ver)
        back = {n: o for o, n in renamed.items()}
        bfs = listed_bytes(base, ver, b_code, bf, bad, "base ", b_addrs)
        # the change's sizes by the base's function starts, after the starts that an own split moves
        split = split_moves(base, head, ver)
        hfs = listed_bytes(head, ver, h_code, hf, bad, "", {n: split.get(a, a) for n, a in b_addrs.items()}, back)
        # By address (a name can always move): the code that this ROM's asm covers in the change, by the change's
        # yaml, list and function starts (splat cuts by them), must be code that it covered in the base, by the
        # base's. So every range that is shared in the base stays shared.
        h_addrs = func_addrs(head, ver)
        more = outside(asm_ranges(head, ver, h_addrs, set(hw), hf), asm_ranges(base, ver, b_addrs, set(bw), bf))
        for lo, hi in more[:5]:
            bad.append(f"{ver}: 0x{lo:08X}-0x{hi:08X} is shared in the base and the ROM's asm in the change")
        # a listed function that has no code in the base (a US function that this version does not have) gets
        # no address in the change
        for o, fs in hf.items():
            for f in fs:
                if not re.fullmatch(rf"func_{ver}_[0-9A-F]{{8}}", f) and back.get(f, f) not in b_addrs and f in h_syms:
                    bad.append(f"{ver}: {o}:{f} has no code in the base, but symbol_addrs.{ver}.txt gives it an address")
        # undefined_syms.<v>.txt: a change adds no line that names a function (an alias moves a function's name)
        fnames = set(b_addrs) | set(h_addrs)
        ub, uh = base / f"undefined_syms.{ver}.txt", head / f"undefined_syms.{ver}.txt"
        if uh.exists():
            old_lines = set(read(ub).splitlines()) if ub.exists() else set()
            for line in read(uh).splitlines():
                ids = set(re.findall(r"[A-Za-z_]\w*", line.split("/*", 1)[0]))
                if line not in old_lines and (ids & fnames or any(re.fullmatch(r"func_\w+", x) for x in ids)):
                    bad.append(f"{ver}: undefined_syms.{ver}.txt adds a line that names a function: {line.strip()[:80]}")
        bt = sum(sum(b - a for a, b in r) for r in b_rng.values()) - sum(v for k, v in bfs.items() if k[0] in b_sh)
        ht = sum(x[0] for x in h_sh.values()) - sum(v for k, v in hfs.items() if k[0] in h_sh)
        nb, nh = len(bw) + sum(map(len, bf.values())) + len(bd), len(hw) + sum(map(len, hf.values())) + len(hd)
        print(f"{ver}: shared objects {len(h_sh)} (base {len(b_sh)}), shared code bytes {ht:,d} (base {bt:,d}), "
              f"listed {nh} (base {nb})")
        if ht < bt:
            bad.append(f"{ver}: the shared code bytes go down")
    # no listed function of BODY_VERSIONS has code for that version in its C body (--bodies), by the base
    # branch's VERSION_<V> values
    import devicecheck  # noqa: E402
    body_bad = listed_bodies(head, devicecheck.version_values(base))
    print(f"listed function bodies: {len(body_bad)} places with code that only the listed version reads")
    bad += body_bad
    if bad:
        print("\n".join(bad))
        sys.exit("FAIL: shared code may not go back to a version's ROM asm, and a listed function's body holds no "
                 "code for that version only (CONTRIBUTING.md, \"Versions\")")


if __name__ == "__main__":
    main()
