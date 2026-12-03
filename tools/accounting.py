#!/usr/bin/env python3
"""accounting.py — prove that every byte of US CPU code is matched C or hand-written asm.

    accounting.py [--tsv OUT]      (run after a build; needs build/conker.us.map and build/conker.us.elf)
    accounting.py --version V [--tsv OUT]   another version (build/V/conker.V.map and .elf): the same
                                   check and figures, where an object that is still that ROM's asm
                                   (conker/unmatched.V.txt) counts as "asm", not as a problem

For every function in the init, game and debugger code segments it determines the origin:
  c     compiled from a C file in conker/src
  hasm  committed hand-written assembly (conker/src/*.s), with the proof rule(s) that apply
It exits non-zero if anything is left over: a GLOBAL_ASM stub, an inline GLOBAL_ASM block, an
asm segment outside src/, a hasm function with no proof, or a statement of a linked src/*.s that is not one of
the forms of a small grammar (instructions with plain operands, labels, a fixed list of directives; data in .text
only as tools/textdata_allow.tsv allows), so that no .s takes its bytes from another file or writes them as data.
With --committed (CI), it also fails if the build links a src/ file that is not the committed blob (such as the
.s that splat writes from the ROM for a hasm entry whose file is not committed).

Proof rules (see AGENTS.md "Hand-written asm"). The rules marked * are computed from the instructions here;
every computed rule was checked to occur 0 times in the 5,761 functions compiled by IDO 5.3.
  a  source-identical      the SDK's own .s, assembled by IDO 5.3, gives the same bytes (tools/hasm_proofs.tsv)
  b* unemittable           cop0/TLB/cache/sync/syscall/eret, 64-bit ops, trapping add/addi/sub, $k0/$k1
  c  uninit-read           dataflow: reads a register that is no ABI input and not written first (hasm_proofs.tsv)
  d* j-or-branch-out       opcode-2 `j`, or a branch that leaves the function
  e* bare-cvt.w            cvt.w.s/cvt.w.d with no ctc1 in the function
  f* frame-layout          store below $sp, ra saved in the argument area or without a frame
  g* no-return             no jr/j: execution falls into the next function
  h* fpr-or-call-abi       odd FPR as an arithmetic operand, or jal without saving ra
  i* mul-nop               6+ mul.s, every one followed by a nop (compiled C peaks at 67%)
  k* same-object           meets a proven function at a non-16-aligned address (IDO pads C .text to 16)
  p  patched               code patched after the compiler: a nop right after a lui, or a dead constant load (hasm_proofs.tsv)
  s  search                no rule applies; no compiler reproduces it from C (tools/hasm_proofs.tsv)
"""
import argparse, collections, hashlib, re, struct, subprocess, sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
M = REPO / "conker"
CODE_SEGS = ("init", "game", "debugger")
VERSION = "us"          # --version: the build that is checked
# The versions with nothing left over (ACCOUNTING.md): their list (conker/unmatched.<v>.txt) has no line, and
# every unnamed data slice of their yaml is an asset, padding or a piece that no object owns, pinned in
# tools/progress.py (leftover_problems). Another version's list is its ROM's asm that is not matched yet.
NOTHING_LEFT = ("us", "eu", "debug")
SYMFILE = None          # another version: the symbol_addrs file that names function starts (the base's)


def build_dir():
    return "build" if VERSION == "us" else f"build/{VERSION}"

HARD = {"mtc0", "mfc0", "tlbr", "tlbwi", "tlbwr", "tlbp", "eret", "cache", "sync", "syscall", "ld", "sd", "ldl",
        "ldr", "sdl", "sdr", "dsll", "dsrl", "dsra", "dsll32", "dsrl32", "dsra32", "daddiu", "daddu", "dsubu",
        "dmult", "dmultu", "ddiv", "ddivu", "dsllv", "dsrlv", "dsrav", "dmfc1", "dmtc1", "addi", "add", "sub"}
FPA = re.compile(r"^(add|sub|mul|div|mov|neg|abs|sqrt)\.[sd]$|^(cvt|trunc|round|floor|ceil)\.\w\.\w$|^c\.\w+\.[sd]$")
STORE = {"sw", "sh", "sb", "swc1", "sdc1", "sd", "swl", "swr"}


def run(cmd):
    r = subprocess.run(cmd, shell=True, capture_output=True, text=True, cwd=M)
    if r.returncode and not r.stdout:
        # the toolchain lives in the container
        sys.path.insert(0, str(Path(__file__).resolve().parent))  # never from the tree under test (--repo)
        import mw
        return mw.run(cmd, M, timeout=1800).stdout
    return r.stdout


def objects():
    """[(start, end, object path)] for every input .text section, from the link map."""
    out = []
    for line in open(M / build_dir() / f"conker.{VERSION}.map"):
        m = re.match(r"^ \.text\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)", line)
        if m and int(m.group(2), 16):
            out.append((int(m.group(1), 16), int(m.group(1), 16) + int(m.group(2), 16), m.group(3)))
    return sorted(out)


def disassembly():
    """{addr: (op, args)} and {addr: symbol name} for the whole ELF."""
    dis = run(f"mips-linux-gnu-objdump -d -M no-aliases --no-show-raw-insn -z {build_dir()}/conker.{VERSION}.elf")
    insns, syms = {}, {}
    for line in dis.splitlines():
        m = re.match(r"^([0-9a-f]{8}) <([^>]+)>:", line)
        if m:
            syms.setdefault(int(m.group(1), 16), m.group(2))
            continue
        m = re.match(r"^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$", line)
        if m:
            insns[int(m.group(1), 16)] = (m.group(2), m.group(3).strip().replace(" ", ""))
    # a static function that IDO declared before defining it leaves no symbol in the ELF; symbol_addrs
    # still names its start, so the manifest keeps one row for each function
    # (another version: the base branch's file, SYMFILE, so that a change's file cannot name a cut)
    for line in (SYMFILE or M / f"symbol_addrs.{VERSION}.txt").read_text().splitlines():
        m = re.match(r"\s*(\w+)\s*=\s*0x([0-9A-Fa-f]+);.*type:func", line)
        if m and int(m.group(2), 16) in insns:
            syms.setdefault(int(m.group(2), 16), m.group(1))
    return insns, syms


def elf_code_symbols():
    """{address: [names]} of the symbols that the ELF defines in its code sections (not absolute ones)."""
    out = collections.defaultdict(list)
    for line in run(f"mips-linux-gnu-objdump -t {build_dir()}/conker.{VERSION}.elf").splitlines():
        m = re.match(r"^([0-9a-f]{8}) .{7} (\.init|\.game|\.debugger)\s+[0-9a-f]{8} (\S+)$", line)
        if m:
            out[int(m.group(1), 16)].append(m.group(3))
    return out


def functions():
    """Split every object's .text at its symbols: [(name, start, ins, object, object end)].
    Bytes before an object's first symbol become a piece of their own, so coverage is total."""
    insns, syms = disassembly()
    out = []
    for start, end, o in objects():
        # (another version's asm labels an address that its code reaches as data, inside a function, with a
        # D_<version>_ name: that is not a function)
        cuts = sorted({start} | {a for a, n in syms.items() if start < a < end and not n.startswith(".")
                                 and not (VERSION != "us" and n.startswith(f"D_{VERSION}_"))})
        for i, a in enumerate(cuts):
            b = cuts[i + 1] if i + 1 < len(cuts) else end
            ins = [(x,) + insns[x] for x in range(a, b, 4) if x in insns]
            if len(ins) * 4 != b - a:
                sys.exit(f"disassembly gap in {o} at 0x{a:08X}")
            out.append((syms.get(a, f"{Path(o).stem}+0x{a - start:X}"), a, ins, o, end))
    return out, insns


def entry_points(pieces, insns):
    """Piece starts that are real entry points: a jal target anywhere, an address stored in data, or the
    target of a j or branch in another object. A label that nothing outside its own object calls, jumps
    to or stores is not an entry point. Its piece is merged into the one before it when the rules are
    computed, so that a label placed inside compiled code cannot create a rule (g, d, k...)."""
    starts = {start: o for _, start, _, o, _ in pieces}
    ranges = sorted((start, end, o) for start, end, o in objects())
    obj_at = {}
    for a in insns:
        lo, hi = 0, len(ranges)
        while lo < hi:
            mid = (lo + hi) // 2
            if ranges[mid][1] <= a:
                lo = mid + 1
            else:
                hi = mid
        if lo < len(ranges) and ranges[lo][0] <= a:
            obj_at[a] = ranges[lo][2]
    entries = set()
    for a, (op, args) in insns.items():
        m = re.search(r"(?:^|,)([0-9a-f]{8})(?:<|$)", args)
        if not m:
            continue
        t = int(m.group(1), 16)
        if t in starts and (op == "jal" or obj_at.get(a) != starts[t]):
            entries.add(t)
    dump = run(f"mips-linux-gnu-objdump -s -j .init_data -j .game_data -j .debugger {build_dir()}/conker.{VERSION}.elf")
    for line in dump.splitlines():
        m = re.match(r"^ ([0-9a-f]{8}) ((?:[0-9a-f]{8} ?){1,4})", line)
        if not m:
            continue
        base = int(m.group(1), 16)
        for k, w in enumerate(m.group(2).split()):
            if (base + 4 * k) not in obj_at and int(w, 16) in starts:
                entries.add(int(w, 16))
    return entries


def renames_by_start(base_entries, head_entries):
    """{base name: new name} for each code object of the base's US yaml that is gone from the change's US yaml
    while another object starts at its address: a rename, whether or not the old source file is left in place
    (tools/listcheck.py's moves counts only real moves)."""
    at = {}
    for n, (start, _, _) in head_entries.items():
        at.setdefault(start, n)
    return {b: at[start] for b, (start, _, _) in base_entries.items() if b not in head_entries and start in at}


def split_holds(func, holder, us_funcs, base_whole, base_listed, head_objects, moved=None):
    """Whether the asm of the listed object `holder` may hold `func`, which the base manifest `us_funcs` gives to
    another object: only after a split or a merge of an object `w` that the base lists whole (so `func` was this
    ROM's asm already). A split: the holder is new to the list (not in the base list at all). A merge: `w` is
    gone from the change's US yaml (`head_objects`, its code objects), not renamed. A boundary moved between two
    objects that both stay (listed whole, by function or not at all) gives neither, and is refused: the manifest
    would file the function under the wrong object. `moved` (base name -> new name: tools/listcheck.py's moves
    and renames_by_start) keeps a renamed object the same object on both sides."""
    moved = moved or {}
    base_name = {new: old for old, new in moved.items()}.get(holder, holder)
    return any(func in us_funcs.get(w, ()) and (base_name not in base_listed
                                                or (w not in head_objects and w not in moved))
               for w in base_whole)


def computed_rules(start, ins):
    r, ops, end = set(), [i[1] for i in ins], start + 4 * len(ins)
    if set(ops) & HARD or any(re.search(r"\$?\bk[01]\b", a) for _, _, a in ins):
        r.add("b")  # includes $k0/$k1, which IDO never allocates
    if "j" in ops:
        r.add("d")
    if any(o in ("cvt.w.s", "cvt.w.d") for o in ops) and "ctc1" not in ops:
        r.add("e")
    alloc = any(o == "addiu" and re.match(r"\$?sp,\$?sp,-\d+$", a) for _, o, a in ins)
    for _, o, a in ins:
        if o.startswith("b") and o != "break":
            m = re.search(r"([0-9a-f]{7,8})(<[^>]*>)?$", a)
            if m and not start <= int(m.group(1), 16) < end:
                r.add("d")
        m = re.match(r"(\$?\w+),(-?\d+)\(\$?sp\)$", a)
        if o in STORE and m:
            off = int(m.group(2))
            if off < 0:
                r.add("f")
            if o == "sw" and m.group(1).lstrip("$") == "ra" and ((off < 0x10 and "jal" in ops) or not alloc):
                r.add("f")
        if FPA.match(o) and any(int(x) % 2 for x in re.findall(r"\$f(\d+)", a)):
            r.add("h")
    if ins and not any(o in ("jr", "j") for o in ops):
        r.add("g")
    if "jal" in ops and not any(o == "sw" and re.match(r"\$?ra,", a) for _, o, a in ins):
        r.add("h")
    muls = [i for i, x in enumerate(ins) if x[1] == "mul.s"]
    if len(muls) >= 6 and all(i + 1 < len(ins) and ins[i + 1][1] == "sll" and
                              ins[i + 1][2].replace("$", "") == "zero,zero,0x0" for i in muls):
        r.add("i")
    return r


def strip_c(text):
    """C text with comments replaced by spaces (newlines kept), scanned in order like the compiler does:
    a `/*` inside a `//` comment or a string does not open a comment, and the reverse."""
    # translation phases 1-2 first: a ??/ trigraph is a backslash, and backslash-newline joins two lines
    # (so a comment can end in "*\\" + newline + "/")
    text = re.sub(r"(?:\\|\?\?/)\r?\n", "", text.replace("??/", "\\"))
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i)); i = j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", text[i:j])); i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1]); i = j + 1
        else:
            out.append(c); i += 1
    return "".join(out)


def linked_sources():
    """{object: source path relative to conker/} for every object of src/ (C or asm) that the build links."""
    linked, in_map = {}, False   # the map lists the discarded input sections first: only the memory map is linked
    for line in (M / build_dir() / f"conker.{VERSION}.map").read_text().splitlines():
        in_map = in_map or line.startswith("Linker script and memory map")
        m = re.search(r"\s0x[0-9a-f]+\s+0x[0-9a-f]+\s+(\S+\.[cs]\.o)$", line.rstrip())
        if in_map and m and m.group(1).startswith(build_dir() + "/src/"):
            linked[m.group(1)] = m.group(1)[len(build_dir()) + 1:-len(".o")]   # build/<v>/src/<p>.s.o -> src/<p>.s
    return linked


def uncommitted_sources(listing, linked):
    """Problems: a C or asm source in src/ of an object that the build links, or include/macro.inc (which every
    such .s includes), that is not a committed file of the tree with the committed contents. A missing .s of a
    `hasm` yaml entry is not an error for splat: it writes the function's ROM asm there during the build, and
    that file would pass every other check.
    `listing` is the output of `git ls-tree -r -z --full-tree HEAD -- conker/src conker/include` for the tree,
    written before the build (CI: on the host, before the build container runs; the container mounts it
    read-only)."""
    blobs = {}
    for entry in Path(listing).read_bytes().split(b"\0"):
        if entry:
            meta, path = entry.split(b"\t", 1)
            mode, _, oid = meta.decode().split()
            blobs[path.decode(errors="surrogateescape")] = (mode, oid)
    if not blobs:
        return [f"{listing} lists no committed file of conker/src"]
    problems = [] if linked else [f"conker.{VERSION}.map links no object of {build_dir()}/src/"]
    for o, rel in sorted(linked.items()) + [("every src/*.s", "include/macro.inc")]:
        p = M / rel
        mode, oid = blobs.get(f"conker/{rel}", (None, ""))
        if mode not in ("100644", "100755"):
            problems.append(f"conker/{rel} is not a committed file, but the build links {o} (splat writes the ROM's asm "
                            "for a hasm entry whose .s is missing: commit the file)")
            continue
        data = p.read_bytes() if p.is_file() and not p.is_symlink() else None
        algo = "sha1" if len(oid) == 40 else "sha256"
        if data is None or hashlib.new(algo, b"blob %d\0" % len(data) + data).hexdigest() != oid:
            problems.append(f"conker/{rel} in the tree is not the committed blob (the build links {o})")
    return problems


def asm_statements(text, backslash, labels=False):
    """The statements of a GNU as file, as the assembler splits them: comments removed (/* */, and # to the end
    of the line), split at newlines and `;`, labels in front removed. Strings are kept whole, so anything in them
    is checked too; a backslash in a string escapes the next character, and a string must end on its line (the
    assembler ends it there). Returns (statements, problem); with `labels`, the statements are (None, statement)
    and the labels (label, None), in order. A `'` outside comments is a problem (a character constant such as '#
    would hide the rest of the line from this scan but not from the assembler), and so is a backslash outside a
    string unless `backslash` (macro arguments: \\a\\b joins two of them)."""
    out, cur, i, n = [], [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            i = n if j < 0 else j + 2
            cur.append(" ")
        elif c == "#":
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif c == '"':
            j = i + 1   # as the assembler reads a string: a backslash escapes the next character
            while j < n and text[j] not in '"\n':
                j += 2 if text[j] == "\\" else 1
            if j >= n or text[j] != '"':
                return [], "a string that does not end on its line"
            cur.append(text[i:j + 1])
            i = j + 1
        elif c == "'" or (c == "\\" and not backslash):
            return [], f"a {c} outside comments"
        elif c in "\n;":
            out.append("".join(cur))
            cur = []
            i += 1
        else:
            cur.append(c)
            i += 1
    out.append("".join(cur))
    items = []   # (label, None) for each label, (None, statement) for each statement, in order
    for x in out:
        x = x.strip()
        m = re.match(r"(?:[\w.$\\]+:\s*)+", x)
        if m:
            items += [(lab, None) for lab in re.findall(r"([\w.$\\]+):", m.group(0))]
            x = x[m.end():]
        if x:
            items.append((None, x))
    return (items if labels else [t for _, t in items if t]), None


def asm_source_problems(linked, regions=None):
    """Problems in the asm that the build assembles from src/: each linked .s must hold its code as text, so every
    statement must be one of the forms of a small grammar (grammar_problems): instructions with plain operands,
    labels, glabel, and a fixed list of directives. Data in .text is allowed only in the regions of
    tools/textdata_allow.tsv. The only file a .s may include is "macro.inc" (include/macro.inc: as looks in the
    current directory first, so conker/macro.inc must not exist), whose statements must be exactly
    MACRO_INC_STATEMENTS. A .s that includes the ROM's bytes (.incbin "conker.<v>.bin", or splat's asm), or that
    writes them as data (.word 0x27BDFFE8) or through a relocation, would match while its committed text is not
    the code."""
    problems, allow, used = [], textdata_allow(), set()
    if (M / "macro.inc").exists() or (M / "macro.inc").is_symlink():
        problems.append("conker/macro.inc exists: `.include \"macro.inc\"` would read it before include/macro.inc")
    files = [rel for o, rel in sorted(linked.items()) if rel.endswith(".s")]
    for rel in files + ["include/macro.inc"]:
        p = M / rel
        text = p.read_text(errors="replace") if p.is_file() and not p.is_symlink() else ""
        items, bad = asm_statements(text, backslash=rel == "include/macro.inc", labels=True)
        if bad:
            problems.append(f"conker/{rel}: {bad}")
        elif rel == "include/macro.inc":
            have = tuple(f"{lab}:" if lab is not None else " ".join(t.split()) for lab, t in items)
            if have != MACRO_INC_STATEMENTS:
                problems.append(f"conker/{rel}: its statements are not the ones that tools/accounting.py allows "
                                "(MACRO_INC_STATEMENTS)")
        else:
            problems += grammar_problems(rel, items, allow, used, regions)
    for (rel, start), (end, _ops, _where, _why) in sorted(allow.items()):
        if (rel, start) not in used and rel in files:
            problems.append(f"conker/{rel}: tools/textdata_allow.tsv allows data in .text from {start} to {end}, "
                            f"but the file's .text has no label {start} (remove the line)")
    return problems


# The statements that include/macro.inc may have, exactly (whitespace collapsed): its three address constants and
# the label macros, which only make a label global (and glabel's a function). A change to macro.inc changes this.
MACRO_INC_STATEMENTS = (
    ".set K0BASE, 0x80000000", ".set K1BASE, 0xA0000000", ".set K2BASE, 0xC0000000",
    ".macro glabel label", ".global \\label", ".type \\label, @function", "\\label:", ".endm",
    ".macro dlabel label", ".global \\label", "\\label:", ".endm",
    ".macro jlabel label", ".global \\label", "\\label:", ".endm",
    ".macro nonmatching name, size", ".endm", ".macro endlabel name", ".endm", ".macro enddlabel name", ".endm")

# The grammar of a linked src/*.s (ACCOUNTING.md, "Committed sources"). Every statement must be one of these forms;
# anything else (.incbin, .reloc, .pushsection, symbol assignment, .type, .ident, a macro, an escape...) is an error.
# The forms are the ones the committed files use: widen them here (the trusted checker) when a new file needs one.
MNEMONICS = set("""
    abs.s add add.s addi addiu addu and andi b bc1f bc1fl bc1t bc1tl beq beql beqz bgez bgtz bgtzl blez bltz
    bltzl bne bnel bnez break c.eq.d c.eq.s c.lt.s c.ole.s c.olt.s c.ule.s c.ult.s cache cfc1 ctc1 cvt.s.w
    cvt.w.s daddiu daddu ddiv div div.s divu dmtc1 dmult dsll dsll32 dsllv dsra32 dsrl dsrl32 dsrlv dsubu eret
    floor.w.s j jal jalr jr lb lbu ld ldc1 ldl ldr lh lhu lui lw lwc1 lwl lwr mfc0 mfc1 mfhi mflo mov.d mov.s
    mtc0 mtc1 mthi mtlo mul.s mult neg neg.s negu nop not or ori sb sd sdc1 sdl sdr sh sll sllv slt slti sltiu
    sltu sqrt.s sra srav srl srlv sub sub.s subu sw swc1 swl syscall tlbp tlbr tlbwi tlbwr trunc.w.s xor
    xori""".split())
_NUM = r"-?(?:0x[0-9A-Fa-f]+|\d+)"
_SYM = r"(?:[A-Za-z_][A-Za-z0-9_]*|\.L[A-Za-z0-9_]+)"
_REG = r"\$(?:zero|at|v[01]|a[0-3]|t[0-9]|s[0-8]|k[01]|gp|sp|fp|ra|f[0-9]|f[12][0-9]|f3[01]|[0-9]|[12][0-9]|3[01])"
_RELOC = rf"%(?:hi|lo)\({_SYM}(?: \+ {_NUM})?\)"
OPERAND = re.compile(rf"{_REG}|{_NUM}|{_SYM}|{_RELOC}|(?:{_NUM}|{_RELOC})?\({_REG}\)|\({_NUM} (?:>>|&) {_NUM}\)")
LABEL = re.compile(rf"{_SYM}")
# directives in any section, exactly
FIXED = {'.include "macro.inc"': None, ".set noat": None, ".set noreorder": None, ".set gp=64": None,
         '.section .text, "ax"': ".text", ".section .rodata": ".rodata", ".section .data": ".data",
         ".section .bss": ".bss"}
# data directives and their arguments: in .rodata/.data/.bss, and in .text only in an allowed region
DATA = {".word": rf"(?:{_NUM}|{_SYM})", ".half": _NUM, ".short": _NUM, ".byte": _NUM, ".float": r"-?\d+\.\d+",
        ".asciz": r'"(?:[ !#-\[\]-~]|\\n)*"', ".space": _NUM, ".balign": _NUM}   # printable ASCII and \n


def textdata_allow():
    """tools/textdata_allow.tsv next to this script (CI: the trusted copy): {(src path, start label): (end label,
    directives, {version: (address, size)}, reason)}. A line allows only those directives in .text from its start
    label to its end label, with no other label or statement between them, and their bytes must be the linked
    ELF's bytes at that version's address (region_placement_problems)."""
    allow, p = {}, Path(__file__).resolve().parent / "textdata_allow.tsv"
    for line in (p.read_text() if p.is_file() else "").splitlines():
        if line.strip() and not line.startswith("#"):
            rel, start, end, ops, places, reason = line.split("\t", 5)
            where = {v: (int(a, 16), int(n, 16)) for v, a, n in re.findall(r"(\w+):0x(\w+)\+0x(\w+)", places)}
            allow[(rel, start)] = (end, {o.strip() for o in ops.split(",")}, where, reason)
    return allow


def region_bytes(op, args):
    """The bytes of a data statement of an allowed region (.float, .asciz, .space), or None."""
    if op == ".float":
        return b"".join(struct.pack(">f", float(a)) for a in args.split(","))
    if op == ".asciz":
        return args[1:-1].replace("\\n", "\n").encode("ascii") + b"\0"
    if op == ".space":
        return bytes(int(args, 0))
    return None


def grammar_problems(rel, items, allow, used, regions=None):
    """Problems: a statement of the .s file `rel` that is not one of the grammar's forms (`items` is
    asm_statements(..., labels=True)), data in .text outside an allowed region, an allowed region that is not
    closed by its end label, or a .globl of a name that the file does not define as a label. `used` collects the
    allow-list entries that the file uses, and `regions` ({(rel, start label): bytes}) the bytes of each region."""
    problems, sec, region, defined, globls = [], ".text", None, set(), []

    def bad(t, why):
        problems.append(f"conker/{rel}: {t[:60]} ({why})")

    for lab, t in items:
        if lab is not None or t.split(None, 1)[0] in ("glabel", "dlabel", "jlabel"):
            name = lab if lab is not None else t.split(None, 1)[1].strip() if len(t.split()) == 2 else ""
            if not LABEL.fullmatch(name):
                bad(t or lab, "not a label of the grammar")
                continue
            defined.add(name)
            if region is not None:
                if name != region[0]:
                    bad(name, f"a label inside the allowed data region that ends at {region[0]}")
                region = None
            if sec == ".text" and (rel, name) in allow:
                used.add((rel, name))
                region = allow[(rel, name)][:2] + (name,)
                if regions is not None:
                    regions[(rel, name)] = b""
            continue
        norm = " ".join(t.split())
        op, _, args = norm.partition(" ")
        if region is not None and op not in region[1]:
            bad(t, f"in the allowed data region that ends at {region[0]}, only {', '.join(sorted(region[1]))} may "
                   "be written")
            continue
        if norm in FIXED:
            sec = FIXED[norm] or sec
            continue
        if op == ".globl" and LABEL.fullmatch(args):
            globls.append(args)
            continue
        if op in DATA:
            ok = all(re.fullmatch(DATA[op], a.strip()) for a in (args.split(",") if op != ".asciz" else [args]))
            if not ok or (op in (".space", ".balign") and "," in args):
                bad(t, "not a data form of the grammar (no fill values, expressions or escapes but \\n)")
            elif (sec == ".text" or op == ".asciz") and (region is None or op not in region[1]):
                bad(t, "data in .text: write the instructions; real data in .text needs a line in "
                       "tools/textdata_allow.tsv")
            elif region is not None:
                data = region_bytes(op, args)
                if data is None:
                    bad(t, "tools/textdata_allow.tsv may allow only .float, .asciz and .space")
                elif regions is not None:
                    regions[(rel, region[2])] += data
            continue
        if op in MNEMONICS and sec == ".text" and region is None and \
                all(OPERAND.fullmatch(a.strip()) for a in (args.split(",") if args else [])):
            continue
        bad(t, "not a statement of the grammar: an instruction with plain operands in .text, a label, glabel, "
               "or one of the directives that tools/accounting.py lists")
    if region is not None:
        bad(region[0], "the allowed data region does not reach its end label")
    for g in globls:
        if g not in defined:
            bad(f".globl {g}", "a .globl of a name that this file does not define as a label")
    return problems


def elf_reader(path):
    """read(address, size): the bytes of the allocated sections of a 32-bit big-endian ELF, or None where no
    section holds all of them (with contents: not .bss)."""
    data = Path(path).read_bytes()
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum = struct.unpack_from(">HH", data, 0x2E)
    secs = []
    for k in range(shnum):
        _name, typ, flags, addr, off, size = struct.unpack_from(">IIIIII", data, shoff + k * shentsize)
        if typ == 1 and flags & 2:   # SHT_PROGBITS, SHF_ALLOC
            secs.append((addr, off, size))

    def read(a, n):
        for addr, off, size in secs:
            if addr <= a and a + n <= addr + size:
                return data[off + a - addr:off + a - addr + n]
        return None
    return read


def region_placement_problems(linked, regions, allow, read, objs):
    """Problems: an allowed .text data region (tools/textdata_allow.tsv) whose bytes, as its directives write them,
    are not the bytes at the address and size that the trusted list gives for this version, or that lie outside
    the .text of the object that links its file. So a region's labels cannot move over code: its bytes can only be
    the pinned data."""
    problems = []
    for (rel, start), data in sorted(regions.items()):
        end, _ops, where, _why = allow[(rel, start)]
        if VERSION not in where:
            problems.append(f"conker/{rel}: tools/textdata_allow.tsv gives no {VERSION} address for the data at "
                            f"{start}")
            continue
        a, n = where[VERSION]
        span = [(lo, hi) for lo, hi, o in objs if linked.get(o) == rel]
        if len(data) != n or read(a, n) != data or not any(lo <= a and a + n <= hi for lo, hi in span):
            problems.append(f"conker/{rel}: the data from {start} to {end} ({len(data)} bytes) is not the linked "
                            f"bytes at 0x{a:08X} (+0x{n:X}) that tools/textdata_allow.tsv pins for {VERSION}")
    return problems


ASM_TOKENS = re.compile(r"\b(GLOBAL_ASM|INCLUDE_ASM|INCLUDE_RODATA|asmproc|__asm__|__asm|asm)\b")


# ACCOUNTING.md's debug summary gives totals of two tables further down. Two pull requests that each delete a
# different row and make the same edit to the total merge without a conflict and leave the total wrong, so the
# debug run checks each total against the sum of its table's Size column.
DOC_TOTALS = (
    ("Debug-only data that no object owns", "| Piece (debug) | Size |"),
    ("Unnamed data slices that no object has yet", "| Slice | Size |"),
)


def doc_total_problems(text):
    """The totals of DOC_TOTALS that are not the sum of the Size column (hex) of their table in ACCOUNTING.md.
    The summary row's last cell is the total; a missing table sums to 0."""
    problems = []
    lines = text.splitlines()
    for label, header in DOC_TOTALS:
        rows = [l for l in lines if l.startswith(f"| {label} ")]
        if len(rows) != 1:
            problems.append(f"ACCOUNTING.md: {len(rows)} summary rows start with \"{label}\" (need one)")
            continue
        cell = rows[0].rstrip().rstrip("|").rsplit("|", 1)[1].strip()
        total = 0 if cell == "-" else int(cell.replace(",", ""))
        heads = [i for i, l in enumerate(lines) if l.startswith(header)]
        if len(heads) > 1:
            problems.append(f"ACCOUNTING.md: {len(heads)} tables start with \"{header}\" (need at most one)")
            continue
        size = n = 0
        for l in lines[heads[0] + 2:] if heads else []:
            if not l.startswith("|"):
                break
            size += int(l.split("|")[2].strip(), 16)
            n += 1
        if size != total:
            problems.append(f"ACCOUNTING.md: \"{label}\" gives {total:,d} bytes, but the {n} rows of its table "
                            f"(\"{header}\") add up to {size:,d}")
    return problems


def source_asm(m):
    """Asm in the C sources and headers: every GLOBAL_ASM, INCLUDE_ASM, INCLUDE_RODATA, asm-processor pragma
    and asm statement outside comments is a problem, except a GLOBAL_ASM block that is one label followed
    only by nops (alignment padding between objects, not code). Returns (problems, padding labels)."""
    problems, pads = [], set()
    files = sorted(p for d in ("src", "include") for p in (m / d).rglob("*") if p.is_file()
                   and p.suffix in (".c", ".h", ".inc", ".inc.c"))
    for p in files:
        s = strip_c(p.read_text(errors="replace"))
        rel = p.relative_to(m)
        for t in ASM_TOKENS.finditer(s):
            line = s[s.rfind("\n", 0, t.start()) + 1:s.find("\n", t.start())].strip()
            if t.group(1) == "GLOBAL_ASM" and re.match(r"GLOBAL_ASM\s*\(\s*$", line) and p.suffix == ".c":
                end = s.find("\n)", t.end())
                words = [w.strip() for w in s[s.find("(", t.end()) + 1:end if end >= 0 else len(s)].splitlines() if w.strip()]
                labels = [w.split()[1] for w in words if re.fullmatch(r"glabel\s+\w+", w)]
                if len(labels) == 1 and all(w == "nop" or w.startswith("glabel") for w in words) and "nop" in words:
                    pads.add(labels[0])  # alignment padding between objects, not code
                    continue
            problems.append(f"asm in a C source: {rel}: {line[:60]}")
    return problems, pads


def leftover_problems(version, yaml_text, list_text=None):
    """The problems of a version of NOTHING_LEFT: a line of its list (`list_text`, None if it has no list) and an
    unnamed data slice of its yaml (`yaml_text`) that tools/progress.py does not pin (progress.leftover_data)."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))   # the trusted copies next to this script
    import progress
    import unmatched as um
    import yaml
    problems = []
    if list_text is not None:
        try:
            whole, funcs, data = um.parse(list_text, f"unmatched.{version}.txt")
        except um.ListError as e:
            return [str(e)]
        lines = whole + [f"{o}:{f}" for o, fs in funcs.items() for f in fs] + [f"{o}:.data" for o in data]
        problems += [f"unmatched.{version}.txt lists {n}: {version} has nothing left over (NOTHING_LEFT)"
                     for n in lines]
    return problems + progress.leftover_data(version, yaml.safe_load(yaml_text))


def figure_problems(version, m, padding, found, total, shared):
    """The problems of the code figures of another version: tools/progress.py must give the figures that this run
    prints. `padding` is the text of tools/padding.tsv, whose rows of the version (version, object, label, bytes)
    must be `found`, the pad rows of its build [(object, label, bytes)]; and progress.code_split, on the tree `m`,
    must give `total` code bytes (without the padding), of which `shared` are shared C or hasm."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))   # the trusted copies next to this script
    import progress
    problems, have = [], []
    for k, line in enumerate(padding.splitlines(), 1):
        f = line.split("\t")
        if not line.strip() or line.startswith("#"):
            continue
        if len(f) != 4 or not f[3].isdigit():
            problems.append(f"tools/padding.tsv:{k}: not version, object, label and bytes, separated by tabs")
        elif f[0] == version:
            have.append((f[1], f[2], int(f[3])))
    if problems:
        return problems
    if sorted(have) != sorted(found):
        rows = "".join(f"\n  {version}\t{o}\t{n}\t{s}" for o, n, s in sorted(found)) or " (none)"
        problems.append(f"tools/padding.tsv: the {version} rows are not the nop padding of the {version} build. "
                        f"The build's rows are:{rows}")
    try:
        fig = progress.code_split(m, version, padding)[0]
    except (Exception, SystemExit) as e:   # listcheck exits on a yaml that it cannot read
        return problems + [f"tools/progress.py cannot count the {version} code: {e}"]
    if (fig["code_bytes"], fig["shared_bytes"]) != (total, shared):
        problems.append(f"tools/progress.py counts {fig['shared_bytes']:,d} of {fig['code_bytes']:,d} {version} code "
                        f"bytes as shared C or hasm, but this build has {shared:,d} of {total:,d}")
    return problems


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--repo", help="the tree to check (default: the one this script is in). CI runs the trusted "
                                   "copy of this script on the tree under test.")
    ap.add_argument("--tsv", help="the manifest to write (default: tools/accounting.tsv of the tree; none for "
                                  "another version)")
    ap.add_argument("--version", default="us", help="the build to check (default us)")
    ap.add_argument("--base", help="conker/ of the base branch (CI: the trusted checkout): another version's asm is "
                                   "checked against the names that its symbol_addrs file had there (default: the tree's)")
    ap.add_argument("--committed", metavar="LISTING",
                    help="`git ls-tree -r -z --full-tree HEAD -- conker/src conker/include` of the tree, written before "
                         "the build (CI): every src/ file that the build links, and include/macro.inc, must be a committed "
                         "file with the committed contents")
    a = ap.parse_args()
    global REPO, M, VERSION
    VERSION = a.version
    if a.repo:
        REPO = Path(a.repo).resolve()
        M = REPO / "conker"
    if VERSION == "us":
        a.tsv = a.tsv or str(REPO / "tools/accounting.tsv")

    listed = {}
    for line in (REPO / "tools/hasm_proofs.tsv").read_text().splitlines():
        if line.strip() and not line.startswith("#"):
            f, rule, ev = line.split("\t", 2)
            listed.setdefault(f, []).append((rule, ev))

    problems, pads = source_asm(M)
    linked_src = linked_sources()
    regions = {}
    problems += asm_source_problems(linked_src, regions)
    problems += region_placement_problems(linked_src, regions, textdata_allow(),
                                          elf_reader(M / build_dir() / f"conker.{VERSION}.elf"), objects())
    if a.committed:
        problems += uncommitted_sources(a.committed, linked_src)
    if VERSION in NOTHING_LEFT:
        lp = M / f"unmatched.{VERSION}.txt"
        problems += leftover_problems(VERSION, (M / f"conker.{VERSION}.yaml").read_text(),
                                      lp.read_text() if lp.exists() else None)
    if VERSION == "debug":
        problems += doc_total_problems((REPO / "ACCOUNTING.md").read_text())
    unmatched, us_funcs, base_names, fparts, us_proofs, base_funcs = set(), {}, {}, {}, {}, []
    listed_asm = []   # (object, function, asm file, instructions, D_<v>_ label addresses) of the C copies
    if VERSION != "us":
        # another version: its ROM asm must be exactly the objects of its list (tools/unmatched.py)
        lp = M / f"unmatched.{VERSION}.txt"
        sys.path.insert(0, str(Path(__file__).resolve().parent))   # the trusted copy next to this script
        import unmatched as um
        # the list that the build used must be the committed one (CI's other checks read the committed blob)
        g = subprocess.run(["git", "-c", "safe.directory=*", "-C", str(REPO), "show", f"HEAD:conker/{lp.name}"],
                           capture_output=True, text=True)
        if g.returncode or g.stdout != lp.read_text():
            problems.append(f"{lp.name} in the tree is not the committed one (git show HEAD:conker/{lp.name})")
        try:
            whole, fparts, data_objs = um.parse(lp.read_text(), lp.name)
        except um.ListError as e:
            problems.append(str(e))
            whole, fparts, data_objs = [], {}, []
        unmatched = set(whole)
        linked, linked_secs = set(), set()
        in_map = False   # the map lists the discarded input sections first: only the memory map is linked
        for line in open(M / build_dir() / f"conker.{VERSION}.map"):
            in_map = in_map or line.startswith("Linker script and memory map")
            m = re.match(r"^ (\.\w+)\s+0x[0-9a-f]+\s+0x([0-9a-f]+) (\S+)", line)
            if m and int(m.group(2), 16) and in_map:
                linked.add(m.group(3))
                linked_secs.add((m.group(3), m.group(1)))
        # the US functions of each object, from the manifest next to this script (CI: the trusted one), and the
        # proof of each US hand-written function: a .s file that this version shares is the same source, so
        # its US proof holds here too (rule k, say, needs its US neighbours, which this version may not share)
        for line in (Path(__file__).resolve().parent / "accounting.tsv").read_text().splitlines():
            f = line.split("\t")
            if len(f) > 6 and not line.startswith("#"):
                us_funcs.setdefault(re.sub(r"^build/src/|\.[cs]\.o$", "", f[6]), set()).add(f[0])
                if f[4] == "hasm" and f[5]:
                    us_proofs[(re.sub(r"^build/src/|\.s\.o$", "", f[6]), f[0])] = set(f[5].split(","))
        # a file that tools/mvfile.py really moved (listcheck.moves) has its base name in that manifest
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import listcheck
        moved = listcheck.moves(Path(a.base), M)[0] if a.base and (Path(a.base) / "conker.us.yaml").exists() else {}
        renamed = dict(moved)
        head_us = listcheck.code_entries(listcheck.read(M / "conker.us.yaml"), "conker.us.yaml")
        head_us_objects = set(head_us)
        if a.base and (Path(a.base) / "conker.us.yaml").exists():
            renamed = dict(renames_by_start(listcheck.code_entries(listcheck.read(Path(a.base) / "conker.us.yaml"),
                                                                   "base conker.us.yaml"), head_us), **moved)
        if moved:
            for old, new in moved.items():
                if old in us_funcs:
                    us_funcs[new] = us_funcs[old]
        # the objects that the base list names whole: all their code was this ROM's asm in the base, so a split of
        # one may give its functions to a new listed object (tools/listcheck.py allows only such a new line)
        base_whole, base_listed = set(), set()
        if a.base and (Path(a.base) / f"unmatched.{VERSION}.txt").exists():
            try:
                b_whole, b_funcs, b_data = um.parse(listcheck.read(Path(a.base) / f"unmatched.{VERSION}.txt"), "base list")
                base_whole, base_listed = set(b_whole), set(b_whole) | set(b_funcs) | set(b_data)
            except um.ListError:
                pass   # reported with the base list's other checks below
        # the names of the base branch's symbol_addrs, by address: a rename in the change cannot make a
        # foreign function look like one of the object's own
        bp = Path(a.base) / f"symbol_addrs.{VERSION}.txt" if a.base else M / f"symbol_addrs.{VERSION}.txt"
        global SYMFILE
        SYMFILE = bp
        base_funcs = sorted({a for a, f in listcheck.symbol_lines(bp, VERSION).values() if f}) if bp.exists() else []
        if bp.exists():
            for line in bp.read_text().splitlines():
                m = re.match(r"\s*(\w+)\s*=\s*0x([0-9A-Fa-f]+);", line)
                if m:
                    base_names[int(m.group(2), 16)] = m.group(1)
        # a function start that a version's own hand-written split moves (tools/listcheck.py split_moves): the
        # base's function starts there at the split's end
        split = listcheck.split_moves(Path(a.base), M, VERSION) if a.base else {}
        base_funcs = sorted({split.get(x, x) for x in base_funcs})
        for old, new in split.items():
            if old in base_names:
                base_names[new] = base_names.pop(old)
        for n in sorted(unmatched):
            shared = [o for o in (f"{build_dir()}/src/{n}.c.o", f"{build_dir()}/src/{n}.s.o") if o in linked]
            if shared:
                problems.append(f"unmatched.{VERSION}.txt lists {n}, but the build links the shared {shared[0]}")
        # an object with listed functions links the C copy that tools/unmatched.py writes: the trusted generator
        # must write the same copy from the tree's source and list, and each asm file that the copy includes
        # must hold the listed function alone
        for n, fs in sorted(fparts.items()):
            o = f"{build_dir()}/src/{n}.c.o"
            if o not in linked:
                problems.append(f"unmatched.{VERSION}.txt lists functions of {n}, but the build does not link {o}")
            gen = M / build_dir() / "gen" / "src" / f"{n}.c"
            try:
                want = um.gen_copy(VERSION, n, fs, M)
            except um.ListError as e:
                problems.append(f"unmatched.{VERSION}.txt: {e}")
                continue
            if not gen.is_file() or gen.is_symlink() or gen.read_text() != want:
                problems.append(f"{gen.relative_to(M)} is not the C copy that tools/unmatched.py writes for {n}")
            for path in re.findall(r'#pragma GLOBAL_ASM\("([^"]+)"\)', want):
                fn = Path(path).stem
                text = (M / path).read_text() if (M / path).is_file() and not (M / path).is_symlink() else ""
                labels = [x for x in re.findall(r"^\s*(?:glabel|jlabel|dlabel|\.globl)\s+([\w.$]+)", text, re.M)
                          if not x.startswith(".L") and not x.startswith(f"D_{VERSION}_")]
                if labels != [fn] or fn not in fs or path != um.asm_path(VERSION, n, fn) or \
                        re.search(r"^\s*\.(section|data|rodata|bss|incbin|include)\b", text, re.M):
                    problems.append(f"{path}: the asm of a listed function must hold that function alone (holds "
                                    f"{', '.join(labels) or 'no function'})")
                    continue
                # its size and its data labels are checked against the base's function starts below
                listed_asm.append((n, fn, path, len(re.findall(r"^\s*/\* [0-9A-F]+ [0-9A-F]{8} [0-9A-F]{8} \*/", text, re.M)),
                                   [int(x, 16) for x in re.findall(rf"^\s*(?:glabel|dlabel)\s+D_{VERSION}_([0-9A-F]{{8}})\b",
                                                                  text, re.M)]))
        # an object whose data is the ROM's links no data of its own
        for n in sorted(data_objs):
            for o in (f"{build_dir()}/src/{n}.c.o", f"{build_dir()}/src/{n}.s.o"):
                own = sorted(sec for obj, sec in linked_secs if obj == o and sec in (".data", ".rodata", ".bss"))
                if own:
                    problems.append(f"unmatched.{VERSION}.txt lists {n}:.data, but the build links {o}({own[0]})")

    rows, byseg = [], collections.defaultdict(collections.Counter)
    proven = {}
    pieces, insns = functions()
    if VERSION != "us":
        # The function starts come from the base branch's symbol_addrs (a change's file, and the splat output
        # that it shapes, could hide a function inside another): an object with listed functions (its C copy
        # holds ROM asm) must have an ELF symbol of its own code at each base function start in it and nowhere
        # else, so each function, C or listed, spans exactly from its base start to the next one. (An object
        # without listed functions is compiled from its C file alone: no ROM asm can hide in it. The game's
        # private libultra copies have no symbol of their own there: their definitions are weak.)
        code_syms = elf_code_symbols()
        starts = set(base_funcs)
        objs = objects()
        for lo, hi, o in objs:
            if not (o.startswith(build_dir() + "/src/") and o.endswith(".c.o")) or \
                    o[len(build_dir()) + 5:-4] not in fparts:
                continue
            want = {x for x in base_funcs if lo <= x < hi}
            have = {x for x in range(lo, hi, 4) if any(not n.startswith(".") and not n.startswith(f"D_{VERSION}_")
                                                       and not n.startswith("$") for n in code_syms.get(x, ()))}
            if want != have:
                odd = sorted(want ^ have)[:3]
                problems.append(f"{o}: its functions start at other addresses than the base symbol_addrs.{VERSION}.txt "
                                f"says (" + ", ".join(f"0x{x:08X}" for x in odd) + ")")
        at = {nm: x for x, ns in code_syms.items() for nm in ns}
        rom_asm = [(lo, hi) for lo, hi, o in objs if o.startswith(f"{build_dir()}/asm/")]
        ends = {o[len(build_dir()) + 5:-4]: hi for lo, hi, o in objs}
        for n, fn, path, count, dlabels in listed_asm:
            fa = at.get(fn)
            if fa is None:
                problems.append(f"{path}: {fn} is not in the ELF")
                continue
            nxt = min([x for x in base_funcs if x > fa] + [ends.get(n, fa)])
            if fa not in starts or count * 4 != min(nxt, ends.get(n, nxt)) - fa:
                problems.append(f"{path}: {count * 4} bytes, but the base symbol_addrs.{VERSION}.txt gives {fn} "
                                f"{min(nxt, ends.get(n, nxt)) - fa}")
            rom_asm.append((fa, fa + count * 4))
            for d in dlabels:   # a label of an address that the code reaches as data, never a function start
                if d in starts or not fa < d < fa + count * 4:
                    problems.append(f"{path}: D_{VERSION}_{d:08X} is a function start or outside {fn}")
        # By address: the code that the build takes from the ROM's asm (asm objects, listed functions' asm) must
        # be code that the base branch's yaml, list and function starts give to the ROM's asm: every range that
        # is shared in the base stays shared, whatever the names.
        bdir = Path(a.base) if a.base else None
        if bdir and (bdir / f"unmatched.{VERSION}.txt").exists() and (bdir / f"conker.{VERSION}.yaml").exists():
            try:
                bw, bf, _ = um.parse(listcheck.read(bdir / f"unmatched.{VERSION}.txt"), "base list")
                cover = listcheck.asm_ranges(bdir, VERSION, listcheck.func_addrs(bdir, VERSION), set(bw), bf)
            except um.ListError as e:
                problems.append(f"base unmatched.{VERSION}.txt: {e}")
                cover = []
            for lo, hi in listcheck.outside(sorted(rom_asm), cover)[:5]:
                problems.append(f"0x{lo:08X}-0x{hi:08X} is the ROM's asm in the build, but shared in the base")
    # rules are computed on runs: a piece that is not an object start and not an entry point belongs to the
    # run of the piece before it (see entry_points)
    # A run starts only at an entry point or where the code changes kind (compiled C, hand-written asm or
    # padding); an object start alone does not begin one. So a compiled function cut into pieces, by labels
    # or by splitting it across .s files, stays one run, and its pieces cannot prove each other (g, d, k).
    entries = entry_points(pieces, insns)

    src_prefix = build_dir() + "/src/"   # shared sources: build/src/ (US) or build/<v>/src/

    def kind_of(name, o):
        if name in pads:
            return "pad"
        return "c" if o.endswith(".c.o") else "hasm" if o.endswith(".s.o") and o.startswith(src_prefix) else "other"
    def ends_routine(ins):
        """The code before ends in a return or an unconditional jump (with its delay slot)."""
        ins = list(ins)
        while ins and (ins[-1][1], ins[-1][2]) in (("nop", ""), ("sll", "zero,zero,0x0")):
            ins.pop()  # alignment padding after the routine
        if len(ins) < 2:
            return False
        op, args = ins[-2][1], ins[-2][2]
        return op in ("jr", "j", "eret") or (op == "beq" and args.startswith("zero,zero,"))
    run_of, runs = {}, collections.OrderedDict()
    prev_kind = prev_obj = cur = None
    for name, start, ins, o, _ in pieces:
        k = kind_of(name, o)
        # a 16-aligned object start after a finished routine is a routine of its own, even if nothing calls
        # it; a compiled function cut in the middle does not end in a return there, so it stays one run
        new_object = o != prev_obj and start % 16 == 0 and cur is not None and ends_routine(runs[cur])
        prev_obj = o
        if start in entries or k != prev_kind or cur is None or new_object:
            cur = start
            runs[cur] = []
        runs[cur].extend(ins)
        run_of[start] = cur
        prev_kind = k
    run_rules = {r: computed_rules(r, i) for r, i in runs.items()}
    for name, start, ins, o, _ in pieces:
        seg = "init" if start < 0x15000000 else "game"
        if start >= 0x16000000:
            seg = "debugger"
        if name in pads:
            kind = "pad"
            if any((op, args) not in (("nop", ""), ("sll", "zero,zero,0x0")) for _, op, args in ins):
                problems.append(f"padding block contains code: {name}")
        elif o.endswith(".c.o") and VERSION != "us" and name in fparts.get(o[len(src_prefix):-len(".c.o")], ()):
            kind = "asm"   # a listed function: the ROM's asm in the C copy of tools/unmatched.py
            byseg["fn"][seg] = byseg["fn"].get(seg, 0) + 4 * len(ins)
        elif o.endswith(".c.o"):
            kind = "c"
        elif o.endswith(".s.o") and o.startswith(src_prefix):
            kind = "hasm"
        elif o.endswith(".s.o"):
            kind = "asm"
            if VERSION == "us" or not o.startswith(f"{build_dir()}/asm/{VERSION}/"):
                problems.append(f"asm outside src/: {name} in {o}")
            elif o[len(f"{build_dir()}/asm/{VERSION}/"):-len(".s.o")] not in unmatched:
                problems.append(f"{VERSION.upper()} asm of an object that unmatched.{VERSION}.txt does not list: "
                                f"{name} in {o}")
            elif not (base_names.get(start, name) in us_funcs.get(o[len(f"{build_dir()}/asm/{VERSION}/"):-len(".s.o")], ())
                      or base_names.get(start, name).startswith(f"func_{VERSION}_")
                      or split_holds(base_names.get(start, name), o[len(f"{build_dir()}/asm/{VERSION}/"):-len(".s.o")],
                                     us_funcs, base_whole, base_listed, head_us_objects, renamed)):
                # a listed object's asm holds its own functions (their US names) and this version's own
                # code (func_<v>_<addr>), never another object's: its yaml entry must not reach into one. A
                # function of an object that the base lists whole was the ROM's asm already (a split of that
                # object, whose functions the manifest of the base still gives to the old object)
                problems.append(f"{VERSION.upper()} asm of {o} holds {name}, which is not a US function of that "
                                "object")
        else:
            continue
        rules = set(run_rules[run_of[start]]) if kind == "hasm" else set()
        own = VERSION != "us" and o.endswith(f"_{VERSION}.s.o")   # this version's own hand-written file
        # a proof row `<version>:<function>` is for that version's own file; a plain row for the shared one
        rules |= {r for r, _ in listed.get(f"{VERSION}:{name}" if own else name, [])}
        if kind == "hasm" and VERSION != "us" and not own:
            rules |= us_proofs.get((o[len(src_prefix):-len(".s.o")], name), set())
        rows.append([name, start, 4 * len(ins), seg, kind, rules, o])
        if kind == "hasm" and rules - {"s"}:
            proven[name] = True

    # a proof row must name a hand-written function: a row left behind by a rename silently stops counting
    hasm_names = {r[0] for r in rows if r[4] == "hasm"}
    for name in sorted({n for n in listed if ":" not in n} - hasm_names if VERSION == "us" else ()):  # another
        # version uses only some; `<version>:<function>` rows are for that version's own files
        problems.append(f"tools/hasm_proofs.tsv: {name} is not a hand-written function (renamed or moved to C?)")
    own_names = {r[0] for r in rows if r[4] == "hasm" and r[6].endswith(f"_{VERSION}.s.o")}
    for name in sorted(n for n in listed if n.startswith(f"{VERSION}:") and n.split(":", 1)[1] not in own_names):
        problems.append(f"tools/hasm_proofs.tsv: {name} is not a hand-written function of a {VERSION} file")

    # k: same object as a proven function across a non-16-aligned boundary (both directions, to a fixpoint)
    rows.sort(key=lambda r: r[1])
    changed = True
    while changed:
        changed = False
        for i, r in enumerate(rows):
            if r[4] != "hasm" or r[0] in proven:
                continue
            for j in (i - 1, i + 1):
                if 0 <= j < len(rows) and rows[j][4] == "hasm" and rows[j][0] in proven:
                    boundary = r[1] if j < i else rows[j][1]
                    if boundary % 16:
                        r[5].add("k")
                        proven[r[0]] = True
                        changed = True
                        break

    import contextlib
    with (open(a.tsv, "w") if a.tsv else contextlib.nullcontext(None)) as out:
        if out:
            out.write("# func\taddr\tbytes\tsegment\torigin\tproof\tobject   (generated by tools/accounting.py)\n")
        for name, start, size, seg, kind, rules, o in rows:
            byseg[seg][kind] += size
            byseg[seg][kind + "_n"] += 1
            if kind == "hasm":
                tier = "proven" if name in proven else ("search" if "s" in rules else "NONE")
                byseg[seg]["hasm_" + tier] += size
                byseg[seg]["hasm_" + tier + "_n"] += 1
                if tier == "NONE":
                    problems.append(f"hasm without proof: {name} ({o})")
            if out:
                out.write(f"{name}\t0x{start:08X}\t{size}\t{seg}\t{kind}\t{','.join(sorted(rules))}\t{o}\n")

    # every byte of each code segment is in the accounting: the code that the build links must span the
    # segment's code in the yaml (a segment that splat read as something else links no .text)
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import listcheck  # noqa: F811 (also imported above for another version)
    spans = listcheck.code_bytes((M / f"conker.{VERSION}.yaml").read_text(), f"conker.{VERSION}.yaml")
    for seg in CODE_SEGS:
        c = byseg[seg]
        tot = c["c"] + c["hasm"] + c["asm"] + c["pad"]
        if tot != spans[seg]:
            problems.append(f"segment {seg}: the linked code is {tot:,d} bytes, the yaml's code {spans[seg]:,d}")
        if VERSION == "us":
            other = f"other {c['asm'] + c['hasm_NONE']:,d}"
        else:
            fn = byseg["fn"].get(seg, 0)
            other = (f"{VERSION.upper()} asm (not yet matched) {c['asm']:,d} ({c['asm_n']}; listed functions "
                     f"{fn:,d})  other {c['hasm_NONE']:,d}")
        print(f"{seg:9s} {tot:9,d} B  C {c['c']:9,d} ({c['c_n']} funcs)  hasm proven {c['hasm_proven']:7,d} "
              f"({c['hasm_proven_n']})  hasm search {c['hasm_search']:5,d} ({c['hasm_search_n']})  "
              f"nop pad {c['pad']:3d}  {other}")
    if VERSION != "us":
        # the nop padding between objects is not code, as in the US figures (tools/progress.py)
        tot = sum(byseg[g][k] for g in CODE_SEGS for k in ("c", "hasm", "asm"))
        done = sum(byseg[g][k] for g in CODE_SEGS for k in ("c", "hasm"))
        pad = sum(byseg[g]["pad"] for g in CODE_SEGS)
        print(f"{VERSION.upper()}: {done:,d} of {tot:,d} code bytes ({100 * done / tot:.2f}%) are shared C or hasm "
              f"(not counted: {pad:,d} bytes of nop padding)")
        found = [(o[len(src_prefix):-len(".c.o")], name, size) for name, _, size, _, kind, _, o in rows if kind == "pad"]
        pp = REPO / "tools/padding.tsv"
        problems += figure_problems(VERSION, M, pp.read_text() if pp.is_file() else "", found, tot, done)
    if problems:
        print("\n".join(problems))
        sys.exit(f"NOT fully accounted: {len(problems)} problem(s)")
    if VERSION == "us":
        print("OK: every function is matched C or hand-written asm with a recorded proof")
    else:
        print(f"OK: every {VERSION.upper()} function is shared C, hand-written asm with a recorded proof, or "
              f"{VERSION.upper()} asm of an object in unmatched.{VERSION}.txt")


if __name__ == "__main__":
    main()
