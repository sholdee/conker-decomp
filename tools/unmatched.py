#!/usr/bin/env python3
"""unmatched.py — build what a version does not match yet from that version's ROM asm.

    unmatched.py split VERSION     write conker/build/VERSION/split.yaml (what splat reads for VERSION)
    unmatched.py gen VERSION [OBJECT...]
                                   after splat: write the C copies with the listed functions swapped for
                                   their asm (conker/build/VERSION/gen/), and gen.mk, which builds them
                                   and remakes a copy when its C file changes (gen VERSION OBJECT)
    unmatched.py check VERSION     fail if conker/unmatched.VERSION.txt names something the split lacks
    unmatched.py stamp VERSION     record the split inputs that splat just read (make extract does it)
    unmatched.py fresh VERSION     fail if the split inputs changed since the last extract (the link
                                   runs it: a link with an old split would build the wrong objects)
    unmatched.py stamps VERSION    make the build's dependencies on the split exact (conker/Makefile runs it
                                   before it builds, whenever the split, the names or the C copies changed;
                                   also for us): see stamps() below

conker/conker.VERSION.yaml is the version's final split: every object that it shares with the shared
source tree has its C or hasm entry, and its .data/.rodata/.bss entries, as in conker.us.yaml.
conker/unmatched.VERSION.txt lists what the shared source does not build for that version yet, one line
each (comments start with #; the names of a group between comment lines are sorted):

    OBJECT              the whole object is the ROM's asm: its c/hasm entry becomes asm, its
                        .data/.rodata/.bss entries data/rodata/bss (EU lists only these)
    OBJECT:FUNCTION     one function of a shared C object. The build compiles a copy of the object's C
                        file in which the function is the ROM's asm (#pragma GLOBAL_ASM of the file that
                        splat writes for it, asm/VERSION/matchings/OBJECT/FUNCTION.s). A US function that
                        the version does not have is left out of the copy; a function that only the
                        version has (func_<version>_<address>) is added to it, after the function before
                        it in the ROM. The copy keeps every line of the file, so line numbers stay.
    OBJECT:.data        the object's .data, .rodata and .bss are the ROM's (data, rodata, bss for splat).
                        Its C code then reaches them at their ROM addresses (tools/rodata_extern.py).

An object switches to the shared source when its lines are removed. There are no stubs in the C files.
The US build has no list: conker.us.yaml is read as it is.
"""
import re
import sys
from pathlib import Path

# the code tree: the current directory when it is one (the Makefile runs this from conker/, also in a
# workspace, whose tools/ is a symlink to the main checkout's), else this checkout's conker/
M = Path.cwd() if (Path.cwd() / "conker.us.yaml").exists() else Path(__file__).resolve().parent.parent / "conker"
ASM_TYPE = {"c": "asm", "hasm": "asm", ".data": "data", ".rodata": "rodata", ".bss": "bss"}
DATA_TYPES = (".data", ".rodata", ".bss")
LIST_RE = re.compile(r"^\s*-\s*\[\s*(0x[0-9A-Fa-f]+)\s*,\s*([.\w]+)\s*,\s*([\w/]+)\s*\]")
DICT_RE = re.compile(r"^\s*-\s*\{.*\}")
LINE_RE = re.compile(r"^(\w+(?:/\w+)*)(?::(\.data|\w+))?$")   # a relative path: no leading /, //, or ..


class ListError(Exception):
    pass


def parse(text, label="list"):
    """(whole objects, {object: [functions]}, objects with ROM data), strictly: every line that is not a
    comment or blank is one of the three forms, once."""
    whole, funcs, data, seen = [], {}, [], set()
    for k, raw in enumerate(text.splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        m = LINE_RE.match(line)
        if not m:
            raise ListError(f"{label}:{k}: not OBJECT, OBJECT:FUNCTION or OBJECT:.data: {line[:80]}")
        if line in seen:
            raise ListError(f"{label}:{k}: {line} is listed twice")
        seen.add(line)
        obj, part = m.groups()
        if part is None:
            whole.append(obj)
        elif part == ".data":
            data.append(obj)
        else:
            funcs.setdefault(obj, []).append(part)
    both = sorted(set(whole) & (set(funcs) | set(data)))
    if both:
        raise ListError(f"{label}: {both[0]} is listed whole and in part")
    return whole, funcs, data


def read_list(ver, root=None):
    path = (root or M) / f"unmatched.{ver}.txt"
    return parse(path.read_text(), path.name)


def listed(ver):
    """The whole objects of the list (their code and data are the ROM's asm)."""
    return read_list(ver)[0]


def convert(ver):
    """(the yaml text for splat, the listed objects that the yaml does not have)"""
    whole, funcs, data = read_list(ver)
    whole, data_only = set(whole), set(data)
    seen = set()
    out = []
    for line in (M / f"conker.{ver}.yaml").read_text().splitlines():
        m = LIST_RE.match(line)
        name = typ = None
        if m:
            typ, name, a, b = m.group(2), m.group(3), m.start(2), m.end(2)
        elif DICT_RE.match(line):
            n = re.search(r"\bname:\s*([\w/]+)", line)
            t = re.search(r"\btype:\s*([.\w]+)", line)
            if n and t:
                typ, name, a, b = t.group(1), n.group(1), t.start(1), t.end(1)
        if name is not None and typ in ("c", "hasm", "asm") + DATA_TYPES:
            seen.add(name)
        if name is not None and typ in ASM_TYPE:
            if name in whole or (name in data_only and typ in DATA_TYPES):
                line = line[:a] + ASM_TYPE[typ] + line[b:]
        elif re.match(r"^\s*base_path:", line):
            line = "  base_path: ../.."   # the file is written to build/VERSION/
        out.append(line)
    return "\n".join(out) + "\n", sorted((whole | set(funcs) | data_only) - seen)


def fingerprint(ver, root=M):
    """A hash of the files that the split of `ver` depends on (the yaml, the list, the names and, where the
    version has them, the forced relocations of reloc_addrs.<ver>.txt)."""
    import hashlib
    h = hashlib.sha1()
    for n in (f"conker.{ver}.yaml", f"unmatched.{ver}.txt", f"symbol_addrs.{ver}.txt"):
        h.update((root / n).read_bytes())
    if (root / f"reloc_addrs.{ver}.txt").exists():
        h.update((root / f"reloc_addrs.{ver}.txt").read_bytes())
    return h.hexdigest()


def is_fresh(ver, root=M):
    stamp = root / "build" / ver / "split.stamp"
    return stamp.exists() and stamp.read_text().strip() == fingerprint(ver, root)


# ---- the C copies (OBJECT:FUNCTION lines) ----

_TOKENS = re.compile(r'//[^\n]*|/\*.*?(?:\*/|\Z)|"(?:\\.|[^"\\\n])*"?|\'(?:\\.|[^\'\\\n])*\'?', re.S)


def blank_comments(text):
    """text with comments and the contents of string and character literals replaced by spaces (newlines
    kept), so that braces and parentheses in them do not count."""
    def blank(m):
        t = m.group(0)
        if t[0] in "\"'":
            return t[0] + re.sub(r"[^\n]", " ", t[1:-1]) + t[-1] if len(t) > 1 else t
        return re.sub(r"[^\n]", " ", t)
    return _TOKENS.sub(blank, text)


def functions_in(text, version, values, where="C copy"):
    """[(name, start, end, active, brace)] of the top-level function definitions of C text that VERSION =
    version compiles: start is the first character of the definition (after the item before it), end is one
    past its closing brace, brace the position of its opening brace. active is None when a conditional that is not a version test (or #if 0) encloses
    the definition (devicecheck.py's reading: its first branch), else True. A port edit (`#ifdef NATIVE_PORT`)
    is read as its original side, the only one that a ROM build compiles, so it is not such a conditional."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import devicecheck
    devicecheck.check_port_edits(text, where)
    s = blank_comments(text)
    pre, _, _ = devicecheck.preprocess(s, version, values, where)
    unknown, depth_other = set(), []
    for k, line in enumerate(s.split("\n"), 1):
        d = re.match(r"\s*#\s*(\w+)(.*)", line)
        word = d.group(1) if d else None
        if word in ("if", "ifdef", "ifndef"):
            other = not (word == "if" and (devicecheck.VERSION_TEST.match("if" + d.group(2)) or
                                           re.fullmatch(r"\s*\(?\s*0\s*\)?\s*", d.group(2)))
                         or devicecheck.PORT_SITE.fullmatch((word + d.group(2)).strip()))
            depth_other.append(other)
        elif word == "endif" and depth_other:
            depth_other.pop()
        if any(depth_other):
            unknown.add(k)
    out = []
    bounds = [0]        # top-level item boundaries: after a `;` or a closing brace
    depth, i, n = 0, 0, len(pre)
    while i < n:
        c = pre[i]
        if c == "{":
            if depth == 0:
                found = None
                for b in reversed(bounds[-24:]):   # a K&R definition's parameter declarations end in `;`
                    head = pre[b:i]
                    if "=" in head or "}" in head:
                        break
                    m = DEF_HEAD.fullmatch(head)
                    if m:
                        found = (b, head, m)
                        break
                if found:
                    b, head, m = found
                    close = match_brace(pre, i)
                    st = b + len(head) - len(head.lstrip())
                    line = pre.count("\n", 0, st) + 1
                    out.append((m.group(1), st, close + 1, None if line in unknown else True, i))
                    i = close + 1
                    bounds.append(i)
                    continue
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                bounds.append(i + 1)
        elif c == ";" and depth == 0:
            bounds.append(i + 1)
        i += 1
    return out


# a function definition's head: declarator (its name is the last identifier before the parameter list that is
# not a keyword), the parameter list, then K&R parameter declarations
DEF_HEAD = re.compile(r"\s*[^;{}()]*?\b(?!(?:void|int|char|short|long|float|double|unsigned|signed|const|"
                      r"static|extern|volatile|register|struct|union|enum|return|sizeof)\b)([A-Za-z_]\w*)\s*"
                      r"\((?:[^;{}()]|\([^;{}()]*\))*\)\s*(?:[^;{}()]*;\s*)*", re.S)


def match_brace(s, i):
    depth = 0
    for k in range(i, len(s)):
        if s[k] == "{":
            depth += 1
        elif s[k] == "}":
            depth -= 1
            if depth == 0:
                return k
    raise ListError("unbalanced braces")


def rom_functions(ver, obj, root=M):
    """[(name, address)] of the functions that splat cut from the version's code of obj, in ROM order."""
    d = root / "asm" / ver / "matchings" / obj
    out = []
    for p in sorted(d.glob("*.s")) if d.is_dir() else []:
        m = re.search(r"^\s*glabel\s+(\w+)\s*\n(?:.*\n)*?\s*/\* [0-9A-F]+ ([0-9A-F]{8}) ", p.read_text(), re.M)
        if not m or m.group(1) != p.stem:
            raise ListError(f"{p}: not one function named {p.stem}")
        out.append((p.stem, int(m.group(2), 16)))
    return sorted(out, key=lambda t: t[1])


def whole_lines(text, st, en):
    """[st, en) widened to whole lines and to the conditionals that it cuts: a definition whose head is
    under #if/#else (one head per version) is removed with every branch of that conditional."""
    st = text.rfind("\n", 0, st) + 1
    e = text.find("\n", en)
    en = len(text) if e < 0 else e
    while True:
        lines = text[st:en].split("\n")
        depth, low = 0, 0
        for l in lines:
            m = re.match(r"\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b", l)
            if not m:
                continue
            w = m.group(1)
            if w in ("if", "ifdef", "ifndef"):
                depth += 1
            elif w == "endif":
                depth -= 1
                low = min(low, depth)
            elif depth == 0:
                low = min(low, -1)   # an #else of a conditional opened before st
        if low < 0:   # take in the #if that opens it
            d, k = 0, st - 1
            while k > 0:
                ls = text.rfind("\n", 0, k - 1) + 1
                m = re.match(r"\s*#\s*(if|ifdef|ifndef|endif)\b", text[ls:k])
                if m:
                    d += -1 if m.group(1) == "endif" else 1
                    if d == 1:
                        break
                k = ls
            if k <= 0:
                raise ListError("a definition under a conditional that does not open")
            st = text.rfind("\n", 0, k - 1) + 1
            continue
        if depth > 0:   # take in the #endif that closes it
            k = en
            d = depth
            while k < len(text) and d:
                ln = text.find("\n", k + 1)
                ln = len(text) if ln < 0 else ln
                m = re.match(r"\s*#\s*(if|ifdef|ifndef|endif)\b", text[k + 1:ln])
                if m:
                    d += -1 if m.group(1) == "endif" else 1
                k = ln
            en = k
            continue
        return st, en


_HEADERS = {}


def header_names(root, src):
    """The identifiers that are followed by `(` in the headers that the C file may include (include/ and
    src/, which holds the headers next to the files that include them): the functions that a header
    declares, and some more."""
    key = str(root)
    if key not in _HEADERS:
        names = set()
        for p in list((root / "include").rglob("*.h")) + list((root / "src").rglob("*.h")):
            names |= set(re.findall(r"\b([A-Za-z_]\w*)\s*\(", blank_comments(p.read_text(errors="replace"))))
        _HEADERS[key] = names
    return _HEADERS[key]


def declaration(text, plain, name, st, brace, declared):
    """The head of the definition of `name` (text[st:brace]) as a one-line declaration without `static`. For
    a K&R definition, `T f();` unless declared() (a header or the file before it declares the function:
    `T f();` could clash with that)."""
    m = re.search(rf"\b{name}\s*\(", plain[st:brace])
    if not m:
        raise ListError(f"cannot read the head of {name}")
    op = st + m.end() - 1
    depth, k = 0, op
    while True:
        depth += {"(": 1, ")": -1}.get(plain[k], 0)
        if depth == 0:
            break
        k += 1
    if plain[k + 1:brace].strip() != "":
        if declared():
            return ""
        head = text[st:op + 1] + ")"
    else:
        head = text[st:k + 1]
    head = re.sub(r"/\*.*?\*/|//[^\n]*", " ", head, flags=re.S)
    head = re.sub(r"\bstatic\b", "", " ".join(head.split())).strip()
    return head + ";"


def asm_path(ver, obj, func):
    return f"asm/{ver}/matchings/{obj}/{func}.s"


def gen_copy(ver, obj, listed_funcs, root=M):
    """The text of obj's C file with the listed functions swapped for their asm, dropped or added."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import devicecheck
    values = devicecheck.version_values(root)
    version = values[f"VERSION_{ver.upper()}"]
    src = root / "src" / f"{obj}.c"
    if not src.is_file() or src.is_symlink():
        raise ListError(f"{obj}: no C file {src}")
    text = src.read_text()
    defs = functions_in(text, version, values, f"src/{obj}.c")
    rom = rom_functions(ver, obj, root)
    rom_names = [n for n, _ in rom]
    listed_funcs = set(listed_funcs)
    active = {}
    braces = {}
    for name, st, en, act, brace in defs:
        if act is False:
            continue
        if name in active:
            raise ListError(f"{obj}: {name} has two definitions that this version may compile")
        active[name] = (st, en, act)
        braces[name] = (st, brace)
    for f in sorted(listed_funcs):
        if f in active and active[f][2] is None:
            raise ListError(f"{obj}: {f} is under a conditional that is not a version test")
        if f not in active and f not in rom_names:
            raise ListError(f"{obj}: {f} is listed, but neither the C file nor the ROM has it")
    for f in rom_names:
        if f not in active and f not in listed_funcs:
            raise ListError(f"{obj}: the ROM's {f} is not in the C file: list {obj}:{f}")
    for f, (st, en, act) in active.items():
        if f not in rom_names and f not in listed_funcs and act:
            raise ListError(f"{obj}: {f} is not in the {ver} ROM: list {obj}:{f}, or put it under #if VERSION")
    # edits: (start, end, replacement); a swapped or dropped definition keeps its line count
    edits = []
    plain = blank_comments(text)
    for f, (st, en, act) in list(active.items()):
        if f in listed_funcs:
            st, en = whole_lines(text, st, en)
            active[f] = (st, en, act)
            keep = "\n" * text.count("\n", st, en)
            if f in rom_names:
                # the asm, then the definition's head as a declaration (the code after it called the function
                # with that type), then #line: the lines after it keep their numbers in the C file
                nxt = text.count("\n", 0, en) + 2
                known = lambda: re.search(rf"\b{f}\s*\(", plain[:braces[f][0]]) or f in header_names(root, src)
                edits.append((st, en, f'#pragma GLOBAL_ASM("{asm_path(ver, obj, f)}")\n'
                                      f'{declaration(text, plain, f, *braces[f], known)}\n#line {nxt}'))
            else:
                edits.append((st, en, keep))
    # a swapped function that is static: its asm defines it as a global, so its prototypes lose `static`
    # (IDO rejects a static function that is declared and called but not defined)
    for f in listed_funcs & set(rom_names):
        for m in re.finditer(rf"\bstatic\b(?=[^;{{}}]*\b{f}\s*\([^;{{}}]*\)\s*;)", plain):
            if not any(st <= m.start() < en for st, en, _ in edits):
                edits.append((m.start(), m.end(), " " * len("static")))
    # a function only the ROM has goes after the one before it in the ROM (or before the first)
    for k, f in enumerate(rom_names):
        if f in active:
            continue
        prev = next((p for p in reversed(rom_names[:k]) if p in active), None)
        if prev is not None:
            at = active[prev][1]
        else:
            nxt = next((p for p in rom_names[k:] if p in active), None)
            if nxt is None:
                raise ListError(f"{obj}: no function of the C file is in the ROM: list the whole object")
            at = active[nxt][0]
        # the pragma takes lines of its own; #line gives the lines after it their numbers in the C file
        line = text.count("\n", 0, at) + 1
        lead = "" if at == 0 or text[at - 1] == "\n" else "\n"
        edits.append((at, at, f'{lead}#pragma GLOBAL_ASM("{asm_path(ver, obj, f)}")\n#line {line}\n'))
    # the order of the copy's functions must be the ROM's
    order = sorted([(st, f) for f, (st, en, act) in active.items() if f in rom_names] +
                   [(at, f) for f in rom_names if f not in active
                    for at in [next(e[0] for e in edits if f'/{f}.s"' in e[2])]],
                   key=lambda t: (t[0], rom_names.index(t[1])))
    if [f for _, f in order] != rom_names:
        raise ListError(f"{obj}: the C file has its functions in another order than the {ver} ROM: list the whole "
                        "object")
    out, pos = [], 0
    for st, en, rep in sorted(edits, key=lambda e: (e[0], e[1])):
        if st < pos:
            raise ListError(f"{obj}: overlapping edits")
        out.append(text[pos:st])
        out.append(rep)
        pos = en
    out.append(text[pos:])
    out.append(f"\n/* {ver}: src/{obj}.c with the functions of unmatched.{ver}.txt swapped (tools/unmatched.py) */\n")
    return "".join(out)


def gen(ver, objs=None, root=M):
    """Write build/<ver>/gen/src/<obj>.c for every object with function lines and build/<ver>/gen.mk (after
    splat); with objs, write only those copies (the build remakes a copy when its C file changes)."""
    whole, funcs, data = read_list(ver, root)
    out_dir = root / "build" / ver / "gen"
    if objs:
        for obj in objs:
            if obj not in funcs:
                raise ListError(f"{obj} has no function lines")
            p = out_dir / "src" / f"{obj}.c"
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(gen_copy(ver, obj, funcs[obj], root))
        return
    want, errors = {}, []
    for obj in sorted(funcs):
        try:
            want[out_dir / "src" / f"{obj}.c"] = (obj, gen_copy(ver, obj, funcs[obj], root))
        except ListError as e:
            errors.append(str(e) if str(e).startswith(obj) else f"{obj}: {e}")
    if errors:
        raise ListError("\n".join(errors))
    for p in out_dir.rglob("*.c") if out_dir.exists() else []:
        if p not in want:
            p.unlink()
    mk = [f"# generated by tools/unmatched.py gen {ver}: the C copies with listed functions swapped for their asm"]
    objs = []
    for p, (obj, text) in want.items():
        p.parent.mkdir(parents=True, exist_ok=True)
        if not p.exists() or p.read_text() != text:
            p.write_text(text)
        o = f"build/{ver}/src/{obj}.c.o"
        objs.append(o)
        deps = sorted(set(re.findall(r'#pragma GLOBAL_ASM\("([^"]+)"\)', text)))
        rel = p.relative_to(root)
        mk.append(f"{o}: {rel} {' '.join(deps)}")
        mk.append(f"{rel}: src/{obj}.c\n\t$(PYTHON) ../tools/unmatched.py gen {ver} {obj}")
    mk.append("GEN_O_FILES := " + " ".join(objs))
    mkp = root / "build" / ver / "gen.mk"
    text = "\n".join(mk) + "\n"
    if not mkp.exists() or mkp.read_text() != text:
        mkp.write_text(text)


# ---- exact dependencies on the split (every version) ----

STAMP_FORMAT = "stamp 1"
OBJ_RE = re.compile(r"build/[^ ()]*\.o")
YAML_ENTRY = re.compile(r"\[[^\[\]]*\]|\{[^{}]*\}")


def build_dir(ver, root=M):
    return root / "build" if ver == "us" else root / "build" / ver


def linked_objects(ver, root=M):
    """The objects that the version's linker script names (as the Makefile's O_FILES reads them)."""
    ld = root / ("conker.ld" if ver == "us" else f"conker.{ver}.ld")
    return set(OBJ_RE.findall(ld.read_text())) if ld.exists() else set()


def drop_object(o):
    """Delete a built object with its dependency file and the notes and facts of rodata_extern.py."""
    for p in (o, Path(f"{o}.d"), Path(f"{o}.notes"), Path(f"{o}.facts")):
        p.unlink(missing_ok=True)


def stamps(ver, root=M):
    """Make an incremental build after a change to the split equal a clean build.

    A C object of the version is compiled from its C file (or from its C copy, build/<v>/gen/src/, when
    the list has function lines for it) and then rewritten by tools/rodata_extern.py from the split yaml.
    Its file dependencies are the sources; what it takes from the split is written here, one stamp file
    per C object (build/<v>/stamps/<object>.stamp): whether it is built from a C copy, its own yaml
    entries (the ones that name it) and the starts of the entries after them (the padding trims). A stamp
    is written only when that text changes, and then the object is deleted with its dependency file (a
    C copy's .d names the copy, which may be gone). build/<v>/stamps.mk makes each object depend on its
    stamp. What rodata_extern.py read from outside the object's entries (a symbol_addrs address, the
    yaml's rodata ranges, the symbols of splat's function files) it wrote to <object>.facts: an object whose facts no longer hold is deleted too.
    Other versions: an object that the linker script no longer names is deleted (an old asm, data or C
    object). The asm objects are splat's output: splat writes their .s files again on every extract."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import rodata_extern
    b = build_dir(ver, root)
    yaml_path = root / "conker.us.yaml" if ver == "us" else b / "split.yaml"
    rel_b = "build" if ver == "us" else f"build/{ver}"
    yaml_text = yaml_path.read_text()
    flat = rodata_extern.flat_segments(yaml_path)
    bss = rodata_extern.bss_entries(yaml_text)
    linked = linked_objects(ver, root)
    if ver == "us":
        objs = sorted(f"build/{p.relative_to(root).with_suffix('')}.c.o" for p in (root / "src").rglob("*.c"))
        gen_objs = set()
    else:
        objs = sorted(o for o in linked if o.startswith(f"build/{ver}/src/") and o.endswith(".c.o"))
        gm = b / "gen.mk"
        m = re.search(r"^GEN_O_FILES :=(.*)$", gm.read_text(), re.M) if gm.exists() else None
        gen_objs = set(m.group(1).split()) if m else set()
    entries = {}
    for m in YAML_ENTRY.finditer(yaml_text):
        for tok in set(re.findall(r"[\w/]+", m.group(0))):
            entries.setdefault(tok, []).append(" ".join(m.group(0).split()))
    for (start, typ, nm, delta), (nxt, _, _, _) in zip(flat, flat[1:] + [(-1, 0, 0, 0)]):
        entries.setdefault(nm, []).append(f"flat {start:#x} {typ} {delta:#x} next {nxt:#x}")
    for (v, t, n), (v2, _, _) in zip(bss, bss[1:] + [(-1, 0, 0)]):
        entries.setdefault(n, []).append(f"bss {v:#x} {t} next {v2:#x}")
    sd = b / "stamps"
    want = {}
    for o in objs:
        name = o[len(rel_b) + len("/src/"):-len(".c.o")]
        lines = [STAMP_FORMAT, f"{o}: {'C copy' if o in gen_objs else 'C file'}"] + entries.get(name, [])
        want[sd / f"{name}.stamp"] = (o, "\n".join(lines) + "\n")
    for p, (o, text) in want.items():
        if not p.exists() or p.read_text() != text:
            drop_object(root / o)
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(text)
    for p in sd.rglob("*.stamp") if sd.exists() else []:
        if p not in want:
            p.unlink()
    # the facts of rodata_extern.py
    tab, rod = None, None
    for o in objs:
        fp = root / f"{o}.facts"
        if not fp.exists():
            continue
        cur = {}
        for line in fp.read_text().splitlines():
            kind, key, _ = line.split(" ", 2)
            if kind == "symaddr":
                tab = tab if tab is not None else rodata_extern.symaddr_table(
                    rodata_extern.symaddr_file(yaml_path, ver))
                cur[(kind, key)] = tab.get(key)
            elif kind == "rodata":
                rod = rod or rodata_extern.digest(rodata_extern.rodata_ranges(flat))
                cur[(kind, key)] = rod
            elif kind == "matchings":   # the symbols that splat wrote in the object's function files
                cur[(kind, key)] = rodata_extern.matchings_digest(yaml_path, ver, key)
            else:
                cur = None
                break
        if cur is None or rodata_extern.format_facts(cur) != fp.read_text():
            drop_object(root / o)
    # what the link no longer names (another version: the linker script names every object of its link)
    if ver != "us" and linked:
        for p in b.rglob("*.o"):
            if str(p.relative_to(root)) not in linked:
                drop_object(p)
    mk = [f"# generated by tools/unmatched.py stamps {ver}: each C object depends on what it reads from the split"]
    mk += [f"{o}: {p.relative_to(root)}" for p, (o, _) in want.items()]
    mkp = b / "stamps.mk"
    text = "\n".join(mk) + "\n"
    if not mkp.exists() or mkp.read_text() != text:
        mkp.write_text(text)
    mkp.touch()   # newer than its inputs: make reads it again only after they change


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in ("split", "gen", "check", "stamp", "fresh", "stamps") or \
            len(sys.argv) > 3 and sys.argv[1] != "gen":
        sys.exit(__doc__)
    cmd, ver = sys.argv[1:3]
    if cmd == "stamps":
        stamps(ver)
        return
    if ver == "us":
        sys.exit("the US build has no unmatched list")
    try:
        if cmd == "stamp":
            (M / "build" / ver).mkdir(parents=True, exist_ok=True)
            (M / "build" / ver / "split.stamp").write_text(fingerprint(ver) + "\n")
            return
        if cmd == "fresh":
            if not is_fresh(ver):
                sys.exit(f"conker.{ver}.yaml, unmatched.{ver}.txt, symbol_addrs.{ver}.txt or reloc_addrs.{ver}.txt changed since the last "
                         f"split: run `make VERSION={ver} extract` (in conker/) first")
            return
        if cmd == "gen":
            gen(ver, sys.argv[3:])
            return
        text, missing = convert(ver)
        if missing:
            sys.exit(f"unmatched.{ver}.txt names objects that conker.{ver}.yaml does not have: {', '.join(missing)}")
        runs, run = [], []
        for line in (M / f"unmatched.{ver}.txt").read_text().splitlines():
            name = line.split("#", 1)[0].strip()
            if name:
                run.append(name)
            else:  # a comment or blank line starts a new group
                runs.append(run)
                run = []
        if any(r != sorted(r) for r in runs + [run]):
            sys.exit(f"unmatched.{ver}.txt: keep the names sorted between comment lines")
        if cmd == "split":
            out = M / "build" / ver / "split.yaml"
            out.parent.mkdir(parents=True, exist_ok=True)
            if not out.exists() or out.read_text() != text:
                out.write_text(text)
    except ListError as e:
        sys.exit(f"unmatched.{ver}.txt: {e}")


if __name__ == "__main__":
    main()
