#!/usr/bin/env python3
"""oracle.py: the host steps of record.sh (README.md).

  oracle.py gen --src conker/src --elf US_ELF --out GEN
      After the US build: writes GEN/trace.c (the trace code: the state list's declarations and constants, oracle.c,
      hooks.c, the level warp of tools/dyntrace/warp.c, a wrapper for each call site of osGetCount and osGetTime
      in game code, and the trampolines of the entry hooks), GEN/state_tab.c and GEN/gen.json (the call sites, the
      state list and the patch plan: each word of the US build that the test ROM changes, with its US value).
  oracle.py check --gen GEN --tree TREE
      After the link of the trace code: every state symbol is in the ELF (GEN/../state.resolved.tsv gets the
      addresses), every call of osGetCount and osGetTime in game code has a wrapper (README.md, "The hook check"),
      and the trace code fits its place. Writes BUILD/load/: the files that the front end writes into the RAM
      before boot (the trace code and the state table).
  oracle.py patch --gen GEN --elf ELF --us-elf US_ELF --trace TRACE_ELF
      Writes the patch plan into ELF (a copy of US_ELF) at the same size, then runs the layout check on the ELF.
  oracle.py layout --us-elf US_ELF --elf ELF --gen GEN [--us-rom ROM --rom TEST_ROM --map TOP_MAP]
      The layout check (README.md, "The layout check"): every symbol of ELF is at its US_ELF address, the sections
      are the same, and the only changed words are the patch plan's. With the ROMs: the test ROM differs from the
      US ROM only in those words, the compressed game segment and the header checksum.
  oracle.py stamp --repo REPO
      Prints the commit and the CRC32 of the uncommitted changes as JSON (record.sh keeps it with the test ROM).
  oracle.py pack --gen GEN --base BASE --tree TREE --run RUNDIR --stamp STAMP --out FILE [header options]
      Writes the recording FILE from the words that the emulator front end drained (RUNDIR/stream.bin), with the
      call-site table (SITES) and each COUNT and TIME record's index in it. It exits 1 if the run did not complete.
"""
import argparse
import difflib
import hashlib
import json
import re
import struct
import subprocess
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent.parent / "tools/dyntrace"))
import orc  # noqa: E402
import route  # noqa: E402
from instrument import find_def  # noqa: E402  (tools/dyntrace/instrument.py)

ORC_HDR = 0x80400200
ORC_CODE, ORC_CODE_END = 0x80410000, 0x8041C000  # trace.ld, oracle.c: where the front end writes the trace code
ORC_ALIAS = 0x10410000 - ORC_CODE  # the trace code runs at 0x10410000: init/Boot/Paging/pagesetup.s maps 0x10400000
# to the physical 0x400000 (its TLB entry 0: 4 MB pages, EntryLo1 0x1001F), so a jal of game code reaches it
ORC_BSS, ORC_BSS_END = 0x8041C000, 0x80420000
ORC_TAB, ORC_TAB_END = 0x80420000, 0x80430000
# The entry words (oracle.c): dyn_orInit writes each function's address into its word of the header. The wrappers
# (hooks.c) test a word to see if the trace code is ready.
ENTRIES = {"dyn_orValue": 0x44, "dyn_orData": 0x48, "dyn_orSched": 0x4C, "dyn_orRecv": 0x50, "dyn_orInit": 0x54,
           "dyn_orMsg": 0x58, "dyn_orPads": 0x5C, "dyn_orTicks": 0x60, "dyn_orSync": 0x64, "dyn_orCountAt": 0x68,
           "dyn_orTimeAt": 0x6C}
# The calls that get a wrapper per call site in game code (hooks.c, orc_count and orc_time), and its prefix.
CALLS = {"osGetCount": ("orc_c", "u32", "orc_count"), "osGetTime": ("orc_t", "OSTime", "orc_time")}


def die(msg):
    sys.exit("oracle: " + msg)


def read_state(path):
    """The entries of state.us.tsv: dicts with name, type, expr, guard, decl; and the list's CRC32."""
    entries = []
    canon = []
    for n, line in enumerate(path.read_text().splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        f = line.split("\t")
        if len(f) != 5:
            die("%s:%d: 5 columns separated by tabs, found %d" % (path, n, len(f)))
        name, typ, expr, guard, decl = (x.strip() for x in f)
        if typ not in orc.TYPES:
            die("%s:%d: unknown type %s" % (path, n, typ))
        entries.append({"name": name, "type": typ, "expr": expr, "guard": guard, "decl": decl,
                        "root": re.match(r"[A-Za-z_]\w*", expr).group(0)})
        canon.append("\t".join((name, typ, expr, guard, decl)))
    return entries, zlib.crc32("\n".join(canon).encode())


def strip_comments(text):
    """text with each comment and the inside of each string or character literal replaced by spaces (newlines
    kept), so that line numbers stay right."""
    out = []
    i = 0
    n = len(text)
    while i < n:
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
        elif text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
        elif text[i] in "\"'":
            j = i + 1
            while j < n and text[j] != text[i] and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            j = min(j + 1, n)
            out.append(text[i] + " " * (j - i - 2) + text[j - 1])  # a string is not code either
        else:
            j = i + 1
            out.append(text[i])
        i = j
    return "".join(out)


def find_sites(text):
    """The lines (1-based) of the calls of osGetCount and osGetTime in text, also through a function-like macro of
    the file, and which call it is. Comments are not sites, nor #define lines; debug-only lines (D_debug_) are
    left out. check() compares the result with the relocations of the build."""
    text = strip_comments(text)
    defs = re.findall(r"^#define\s+(\w+)\(\)(.*)$", text, re.M)
    macros = {}
    while True:  # macros of macros too (areaparticles.c: RANDOM_U16() is (RANDOM() & 0xFFFF))
        known = dict(macros)
        for name, body in defs:
            for callee, call in [(c, c) for c in CALLS] + list(known.items()):
                if name not in macros and re.search(r"\b%s\s*\(" % callee, body):
                    macros[name] = call
        if macros == known:
            break
    sites = []
    for n, line in enumerate(text.splitlines(), 1):
        if line.lstrip().startswith("#") or "D_debug_" in line:
            continue
        for name, call in [(c, c) for c in CALLS] + list(macros.items()):
            if re.search(r"\b%s\s*\(" % name, line) and not re.search(r"\b(u32|OSTime|extern)\s+%s\b" % name, line):
                sites.append((n, call))
    return sites


def enclosing_function(text, line_no):
    """The name of the function whose body holds line line_no, or None."""
    off = sum(len(x) + 1 for x in text.split("\n")[:line_no - 1])
    best = None
    for m in re.finditer(r"^[A-Za-z_][^;{}()#]*?\b(\w+)\s*\(", text, re.M):
        if m.start() > off:
            break
        try:
            d = find_def(text[m.start():], m.group(1))
        except (ValueError, IndexError):  # not a definition that find_def can read
            continue
        if not d or d[0] != 0:
            continue
        brace = m.start() + d[1]
        end = text.find("\n}", brace)
        if brace < off < end:
            best = m.group(1)
    return best


def elf_index(path):
    """(data, the loaded sections, {name: address}, the names defined twice, the sorted function addresses) of an
    ELF. A loaded section has bytes in the file (SHT_PROGBITS, SHF_ALLOC)."""
    data, secs, syms = elf_parts(path)
    loaded = [x for x in secs if x["type"] == 1 and x["flags"] & 2 and x["size"]]
    addr = {}
    dup = set()
    for name, value, _, _, shndx in syms:
        if name and shndx:
            if name in addr and addr[name] != value:
                dup.add(name)
            addr.setdefault(name, value)
    funcs = sorted({v for _, v, _, info, shndx in syms if info & 0xF == 2 and shndx})
    return data, loaded, addr, dup, funcs


def word_at(elf, vaddr):
    """(file offset, word) of the word at vaddr in an elf_index."""
    data, loaded = elf[0], elf[1]
    hit = [x for x in loaded if x["addr"] <= vaddr < x["addr"] + x["size"]]
    if len(hit) != 1:
        die("0x%08X is in %d loaded sections, not 1" % (vaddr, len(hit)))
    off = hit[0]["offset"] + vaddr - hit[0]["addr"]
    return off, struct.unpack_from(">I", data, off)[0]


def func_range(elf, name):
    """[start, end) of a function: from its symbol to the next function symbol."""
    _, _, addr, dup, funcs = elf
    if name not in addr:
        die("no symbol %s in the US ELF" % name)
    if name in dup:
        die("two symbols %s in the US ELF: a patch needs one" % name)
    start = addr[name]
    return start, min((v for v in funcs if v > start), default=start + 4)


def jal(target):
    return 0x0C000000 | (target >> 2 & 0x3FFFFFF)


def branch_target(w, pc):
    """The target of a jump or branch word at pc (None for another word; a jump through a register gives -1)."""
    op = w >> 26
    if op in (2, 3):
        return ((pc + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
    if op == 0 and w & 0x3F in (8, 9):
        return -1
    if op in (1, 4, 5, 6, 7, 20, 21, 22, 23) or (op == 17 and (w >> 21) & 0x1F == 8):
        off = w & 0xFFFF
        return pc + 4 + ((off - 0x10000 if off & 0x8000 else off) << 2)
    return None


def plan_call(elf, func, callee, wrapper, n, what):
    """The jal sites of callee in func: n of them, else the build fails."""
    start, end = func_range(elf, func)
    old = jal(func_range(elf, callee)[0])
    sites = [p for p in range(start, end, 4) if word_at(elf, p)[1] == old]
    if len(sites) != n:
        die("%s: %d jal of %s in %s, the plan says %d" % (what, len(sites), callee, func, n))
    return [{"what": what, "vaddr": p, "old": old, "wrapper": wrapper, "form": "jal"} for p in sites]


def plan_entry(elf, func, wrapper):
    """The entry patch of func (j wrapper; nop) and its trampoline: the two words it moves, then a jump back."""
    start, end = func_range(elf, func)
    w0, w1 = word_at(elf, start)[1], word_at(elf, start + 4)[1]
    if branch_target(w0, start) is not None or branch_target(w1, start + 4) is not None:
        die("entry hook %s: its first two words are a jump or a branch" % func)
    for p in range(start, end, 4):
        if branch_target(word_at(elf, p)[1], p) in (start, start + 4):
            die("entry hook %s: the word at 0x%08X branches to its first two words" % (func, p))
    tramp = [w0, w1, 0x08000000 | ((start + 8) >> 2 & 0x3FFFFFF), 0]
    return ([{"what": "entry " + func, "vaddr": start, "old": w0, "wrapper": wrapper, "form": "j"},
             {"what": "entry " + func, "vaddr": start + 4, "old": w1, "new": 0}],
            "static const u32 orc_tr_%s[4] = { 0x%08X, 0x%08X, 0x%08X, 0 }; /* %s: 2 words, j 0x%08X */"
            % (func, w0, w1, tramp[2], func, start + 8))


def plan_tamper(elf):
    """The seven anti-tamper checks of tools/dyntrace (levelpatch.TAMPER_SUMS): each `if (sum != X)` is lui and ori
    (or addiu) of X, then a beq, bne, beql or bnel with that register. The branch gets $zero for both registers:
    beq and beql then always branch, bne and bnel never, the outcome of sum == X."""
    import levelpatch
    data, loaded = elf[0], elf[1]
    code = [x for x in loaded if x["flags"] & 4]
    out = []
    for text in levelpatch.TAMPER_SUMS["us"]:
        x = int(text, 16)
        hits = []
        for sec in code:
            words = struct.unpack_from(">%dI" % (sec["size"] // 4), data, sec["offset"])
            for i, w in enumerate(words):
                if w >> 26 != 15:  # lui
                    continue
                r = (w >> 16) & 0x1F
                hi = w & 0xFFFF
                for k in range(i + 1, min(i + 3, len(words))):
                    v = words[k]
                    if (v >> 21) & 0x1F == r and (v >> 16) & 0x1F == r and (
                            (v >> 26 == 13 and (hi << 16 | v & 0xFFFF) == x) or
                            (v >> 26 == 9 and ((hi << 16) + (v & 0xFFFF) - (0x10000 if v & 0x8000 else 0))
                             & 0xFFFFFFFF == x)):
                        for j in range(k + 1, min(k + 9, len(words))):
                            b = words[j]
                            if b >> 26 in (4, 5, 20, 21) and r in ((b >> 21) & 0x1F, (b >> 16) & 0x1F):
                                hits.append((sec["addr"] + 4 * j, b))
                                break
        if len(hits) != 1:
            die("the anti-tamper check of %s: %d compare branches found, not 1" % (text, len(hits)))
        p, b = hits[0]
        out.append({"what": "anti-tamper " + text, "vaddr": p, "old": b, "new": b & ~0x03FF0000})
    return out


def plan_warp(elf, src):
    """The level warp of tools/dyntrace: entry 3 of gFrontEndStateHandlers points at dyn_menuPagesHook (warp.c, in
    the trace code), which calls the function that the entry held. Returns (the patch, that function's name)."""
    import levelpatch
    for path in sorted(src.rglob("*.c")):
        text = path.read_text(errors="replace")
        m = levelpatch.HANDLERS.search(text)
        if m:
            break
    else:
        die("the warp: no definition of gFrontEndStateHandlers")
    entries = text[m.end():text.index("};", m.end())].split(",")
    name = entries[3].strip()
    at = elf[2]["gFrontEndStateHandlers"] + 12
    old = func_range(elf, name)[0]
    if word_at(elf, at)[1] != old:
        die("the warp: entry 3 of gFrontEndStateHandlers is not %s" % name)
    return {"what": "warp", "vaddr": at, "old": old, "wrapper": "dyn_menuPagesHook", "form": "word"}, name


def cmd_gen(a):
    src = Path(a.src)
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    entries, crc = read_state(Path(a.state))
    elf = elf_index(Path(a.elf))
    patches = []
    tramps = []
    for line in Path(a.hooks).read_text().splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        kind, func, callee, wrapper, n = line.split("\t")
        if kind == "call":
            patches += plan_call(elf, func, callee, wrapper, int(n), "call %s %s" % (func, callee))
        elif kind == "entry":
            p, t = plan_entry(elf, func, wrapper)
            patches += p
            tramps.append(t)
        else:
            die("hooks.tsv: unknown kind %s" % kind)
    files = []
    sites = []
    for path in sorted(src.rglob("*.c")):  # the game code (init code does not read the count, README.md)
        rel = str(path.relative_to(src))
        if rel.startswith(("init/", "libultra/")):
            continue
        text = path.read_text(errors="replace")
        if "osGetCount" not in text and "osGetTime" not in text:
            continue
        found = find_sites(text)
        if not found:
            continue
        files.append(rel)
        ordinals = {}
        for line_no, call in sorted(found):
            func = enclosing_function(text, line_no)
            if func is None:
                die("%s:%d: the call is not inside a function" % (rel, line_no))
            sites.append({"path": rel, "line": line_no, "call": call, "function": func,
                          "ordinal": ordinals.get(func, 0), "file": len(files)})
            ordinals[func] = ordinals.get(func, 0) + 1
    # each site's jal: the sites of one call in one function, in line order, are its jal words in address order
    groups = {}
    for i, site in enumerate(sites):
        groups.setdefault((site["function"], site["call"]), []).append(i)
    thunks = []
    for (func, call), idx in sorted(groups.items()):
        jals = plan_call(elf, func, call, None, len(idx), "the %s calls of %s" % (call, func))
        for i, p in zip(idx, jals):
            prefix, ctype, impl = CALLS[call]
            p["wrapper"] = "%s%d" % (prefix, i)
            p["what"] = "%s %s:%d" % (call, sites[i]["path"], sites[i]["line"])
            patches.append(p)
            thunks.append("%s %s%d(void) { return %s(0x%X); }"
                          % (ctype, prefix, i, impl, sites[i]["file"] << 16 | sites[i]["line"]))
    patches += plan_tamper(elf)
    warp, menu_pages = plan_warp(elf, src)
    patches.append(warp)
    seen = set()
    for p in patches:
        if p["vaddr"] in seen:
            die("two patches of the word at 0x%08X" % p["vaddr"])
        seen.add(p["vaddr"])

    n = len(entries)
    decls = []
    for e in entries:
        if e["decl"] != "-" and e["decl"] not in decls:
            decls.append(e["decl"])
    tab = []
    for i, e in enumerate(entries):
        call = re.fullmatch(r"(\w+)\(\)", e["expr"])
        if call:  # a function of the trace code that computes the value
            tab.append("    (unsigned int)%s, 0, 4, /* %d %s */" % (call.group(1), i, e["name"]))
        elif e["guard"] == "-":
            tab.append("    (unsigned int)&%s, 0, sizeof(%s), /* %d %s */" % (e["expr"], e["expr"], i, e["name"]))
        else:
            if not e["expr"].startswith(e["guard"]):
                die("state entry %s: the expression must start with its guard (the pointer)" % e["name"])
            # the offset after the pointer, from a null pointer of the guard's type (IDO folds it)
            tab.append("    (unsigned int)&%s, (unsigned int)&(0 ? %s : 0)%s, sizeof(%s), /* %d %s */"
                       % (e["guard"], e["guard"], e["expr"][len(e["guard"]):], e["expr"], i, e["name"]))
    c = ["/* ---- port/oracle: generated by oracle.py gen from state.us.tsv and oracle.c; never committed ---- */",
         "#include <ultra64.h>", '#include "structs.h"', '#include "version.h"',
         "#define ORC_STATE_N %d" % n, "#define ORC_STATE_MASKS %d" % orc.state_masks(n),
         "#define ORC_STATE_CRC 0x%08X" % crc]
    c.append("s32 %s();" % "();\ns32 ".join(ENTRIES))
    c.append("#define ORC_ENTRIES %s" % " ".join("ORC(0x%02X) = (u32)%s;" % (w, f) for f, w in ENTRIES.items()
                                                  if f != "dyn_orInit"))
    c += decls
    c.append(Path(a.runtime).read_text())
    c.append("/* the trampolines of the entry hooks (hooks.tsv): words of the US build, run from .rodata */")
    c += tramps
    c.append(Path(a.wrappers).read_text())
    c.append("/* the call sites of osGetCount and osGetTime in game code */")
    c += thunks
    c.append("/* the level warp of tools/dyntrace (its warp.c), without the multiplayer setup */")
    c.append("#define DYN_MENU_PAGES %s" % menu_pages)
    c.append((HERE.parent.parent / "tools/dyntrace/warp.c").read_text())
    c.append("s32 dyn_mpWarpSetup(s32 row, s32 bots) {\n    return 0;\n}")
    (out / "trace.c").write_text("\n".join(c) + "\n")
    # the state table: compiled, not linked (record.sh); check() reads its words and relocations
    t = ["/* ---- port/oracle: generated by oracle.py gen from state.us.tsv; compiled, never linked ---- */",
         "/* the trace code: the declarations that it sees */",
         "#include \"trace.c\""]
    t.append("/* Per entry: the address (of the pointer, for an entry behind one; of the function, for a function),\n"
             " * the offset after the pointer, the size. */\nunsigned int orc_tab[] = {\n%s\n};\n" % "\n".join(tab))
    # the type check: IDO warns (709) when the entry's C type is not its type column, the sign too; check() reads
    # the warnings. Never called.
    t.append("void orc_typeCheck(void) {")
    checks = {}
    for i, e in enumerate(entries):
        if not re.fullmatch(r"\w+\(\)", e["expr"]):
            checks[len("\n".join(t).split("\n")) + 1] = i
            t.append("    { %s *p_; p_ = &(%s); }" % (e["type"], e["expr"]))
    t.append("}")
    (out / "state_tab.c").write_text("\n".join(t) + "\n")
    (out / "gen.json").write_text(json.dumps({"files": files, "sites": sites, "state_crc": crc, "state": entries,
                                               "type_checks": checks, "patches": patches}, indent=1))
    print("oracle: %d state entries (CRC 0x%08X), %d call sites of osGetCount or osGetTime in %d files, %d words "
          "to patch" % (n, crc, len(sites), len(files), len(patches)))


# The objects that may call osGetCount and osGetTime with no wrapper, and why (README.md, "The hook check").
UNHOOKED = {
    "libultra/": "the SDK itself (its timers, osGetTime, the VI manager, the pak id and osContInit's wait)",
    "init/Sched/SchedInit/schedinit.c": "the pre-NMI thread: the wait after the reset button, not a main-thread read",
}


def r26_calls(path, names):
    """The R_MIPS_26 relocations (jal) of an ELF32 big-endian object to the symbols of names: a list of (function,
    symbol). The function is the STT_FUNC symbol of .text that holds the relocated word."""
    data = path.read_bytes()
    if data[:6] != b"\x7fELF\x01\x02":
        die("%s: not an ELF32 big-endian object" % path)
    shoff = struct.unpack_from(">I", data, 0x20)[0]
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", data, 0x2E)
    secs = [struct.unpack_from(">10I", data, shoff + i * shentsize) for i in range(shnum)]

    def cstr(off):
        return data[off:data.index(b"\0", off)].decode()

    out = []
    for sec in secs:
        if sec[1] != 9:  # SHT_REL
            continue
        symtab = secs[sec[6]]
        strtab = secs[symtab[6]]
        syms = [struct.unpack_from(">IIIBBH", data, symtab[4] + j * 16) for j in range(symtab[5] // 16)]
        funcs = sorted((s[1], cstr(strtab[4] + s[0])) for s in syms if s[3] & 0xF == 2 and s[5] == sec[7])
        for r in range(sec[5] // 8):
            off, info = struct.unpack_from(">II", data, sec[4] + r * 8)
            if info & 0xFF != 4:  # R_MIPS_26
                continue
            name = cstr(strtab[4] + syms[info >> 8][0])
            if name in names:
                out.append((max((f for f in funcs if f[0] <= off), default=(0, "?"))[1], name))
    return out


def state_table(obj, entries, syms):
    """The words of the state table (oracle.c, orc_state; 2 per entry) from the compiled state_tab.c: each entry's
    address and flags, and its second word. Fails when an entry's size (sizeof) is not its type's."""
    data = obj.read_bytes()
    shoff = struct.unpack_from(">I", data, 0x20)[0]
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", data, 0x2E)
    secs = [struct.unpack_from(">10I", data, shoff + i * shentsize) for i in range(shnum)]

    def cstr(off):
        return data[off:data.index(b"\0", off)].decode()

    names = [cstr(secs[shstrndx][4] + sec[0]) for sec in secs]
    di = names.index(".data")
    symtab = [sec for sec in secs if sec[1] == 2][0]
    strtab = secs[symtab[6]]
    syment = [struct.unpack_from(">IIIBBH", data, symtab[4] + j * 16) for j in range(symtab[5] // 16)]
    start = [s[1] for s in syment if cstr(strtab[4] + s[0]) == "orc_tab"][0]
    n = 3 * len(entries)
    words = list(struct.unpack_from(">%dI" % n, data, secs[di][4] + start))
    for sec in secs:
        if sec[1] == 9 and sec[7] == di:  # .rel.data: R_MIPS_32, the addend is the word
            for r in range(sec[5] // 8):
                off, info = struct.unpack_from(">II", data, sec[4] + r * 8)
                if not start <= off < start + 4 * n:
                    continue
                name = cstr(strtab[4] + syment[info >> 8][0])
                if info & 0xFF != 2 or name not in syms:
                    die("state table: relocation %d to %s" % (info & 0xFF, name))
                k = (off - start) // 4
                words[k] = (words[k] + syms[name]) & 0xFFFFFFFF
    out = []
    for i, e in enumerate(entries):
        addr, second, size = words[3 * i:3 * i + 3]
        want = {"u8": 1, "s8": 1, "u16": 2, "s16": 2}.get(e["type"], 4)
        if size != want:
            die("state entry %s: type %s, but sizeof(%s) is %d" % (e["name"], e["type"], e["expr"], size))
        if re.fullmatch(r"\w+\(\)", e["expr"]):
            out += [0xA0000000, addr]
        else:
            if not 0x80000000 <= addr < 0x80400000:
                die("state entry %s: address 0x%08X is not in RAM" % (e["name"], addr))
            flags = size | (0x10 if e["guard"] != "-" else 0)
            out += [(addr & 0xFFFFFF) | 0x80000000 | flags << 24, second]
    return out


def elf_parts(path):
    """(data, sections, symbols) of an ELF32 big-endian file. A section: dict name, type, flags, addr, offset,
    size, link, info. A symbol: (name, value, size, info, shndx)."""
    data = path.read_bytes()
    if data[:6] != b"\x7fELF\x01\x02":
        die("%s: not an ELF32 big-endian file" % path)
    shoff = struct.unpack_from(">I", data, 0x20)[0]
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", data, 0x2E)
    raw = [struct.unpack_from(">10I", data, shoff + i * shentsize) for i in range(shnum)]

    def cstr(off):
        return data[off:data.index(b"\0", off)].decode()

    secs = [dict(name=cstr(raw[shstrndx][4] + r[0]), type=r[1], flags=r[2], addr=r[3], offset=r[4], size=r[5],
                 link=r[6], info=r[7]) for r in raw]
    syms = []
    for sec in secs:
        if sec["type"] == 2:  # SHT_SYMTAB
            strtab = secs[sec["link"]]["offset"]
            for j in range(sec["size"] // 16):
                name, value, size, info, _, shndx = struct.unpack_from(">IIIBBH", data, sec["offset"] + j * 16)
                syms.append((cstr(strtab + name), value, size, info, shndx))
    return data, secs, syms


def check_trace(build):
    """The linked trace code (BUILD/trace.elf, from trace.ld): checks that it has no .data and that it fits its
    place. Returns (the image to write at ORC_CODE, {function: address}, the sizes)."""
    data, secs, syms = elf_parts(build / "trace.elf")
    by = {sec["name"]: sec for sec in secs}
    if by.get(".data", {}).get("size", 0):
        die("the trace code has a .data section (%d bytes): dyn_orInit clears the statics, so an initialized "
            "static would be lost. Use a zero static and set it in dyn_orInit" % by[".data"]["size"])
    image = bytearray()
    for name in (".text", ".rodata"):
        sec = by.get(name)
        if sec and sec["size"]:
            at = sec["addr"] - ORC_ALIAS - ORC_CODE
            image[len(image):at] = bytes(max(0, at - len(image)))
            image[at:at + sec["size"]] = data[sec["offset"]:sec["offset"] + sec["size"]]
    if by[".text"]["addr"] != ORC_CODE + ORC_ALIAS or ORC_CODE + len(image) > ORC_CODE_END:
        die("the trace code is 0x%X bytes at 0x%08X; its place is 0x%08X-0x%08X"
            % (len(image), by[".text"]["addr"], ORC_CODE + ORC_ALIAS, ORC_CODE_END + ORC_ALIAS))
    bss = by.get(".bss", {"addr": ORC_BSS, "size": 0})
    if bss["size"] and not (ORC_BSS <= bss["addr"] and bss["addr"] + bss["size"] <= ORC_BSS_END):
        die("the trace code's statics are 0x%X bytes at 0x%08X; their place is 0x%08X-0x%08X"
            % (bss["size"], bss["addr"], ORC_BSS, ORC_BSS_END))
    funcs = {n: v for n, v, _, info, _ in syms if info & 0xF == 2
             and ORC_CODE + ORC_ALIAS <= v < ORC_CODE_END + ORC_ALIAS}
    for name in ENTRIES:
        if name not in funcs:
            die("the trace code has no function %s (ENTRIES)" % name)
    return bytes(image), funcs, (by[".text"]["size"], len(image), bss["size"])


# The game's memory layout (init/Heap/MemoryLayout/memorylayout.c): orarun.py stops the run if one of them puts game
# memory into the upper RAM (gExpansionPak set, or an end above 0x80400000).
GUARD_SYMBOLS = ("gExpansionPak", "gHeapEnd", "gRdpOutputBufferEnd", "gDecompressWork")


def check_types(gen, log):
    """Fails on an entry whose C type is not its type column, sign included: the compile of state_tab.c warns
    (IDO warning 709, an incompatible pointer assignment) in orc_typeCheck."""
    bad = []
    for m in re.finditer(r"Warning (\d+): /gen/state_tab\.c, line (\d+): (.*)", log.read_text(errors="replace")):
        i = gen["type_checks"].get(m.group(2))
        if i is not None:
            e = gen["state"][i]
            bad.append("%s: type %s, but %s is not of that C type (%s)" % (e["name"], e["type"], e["expr"],
                                                                         m.group(3).strip()))
    if bad:
        die("state entries of the wrong type:\n  " + "\n  ".join(bad))


def check_relocations(objdir, gen):
    """Fails on a call of osGetCount or osGetTime in an object outside UNHOOKED that the site table does not have
    (gen makes a wrapper for each site of the table). Returns the number of functions with sites."""
    built = set()
    for obj in sorted(objdir.rglob("*.o")):
        rel = str(obj.relative_to(objdir))[:-2]
        if any(rel.startswith(u) for u in UNHOOKED):
            continue
        for func, name in r26_calls(obj, tuple(CALLS)):
            built.add((rel, func, name))
    table = {(s["path"], s["function"], s["call"]) for s in gen["sites"]}
    if built - table:
        die("calls of osGetCount or osGetTime that the trace code does not see:\n  "
            + "\n  ".join("%s: %s calls %s" % x for x in sorted(built - table)))
    if table - built:
        die("sites of the table with no call in the build: %s" % sorted(table - built))
    return len({(p, f) for p, f, _ in built})


def cmd_check(a):
    gen = json.loads((Path(a.gen) / "gen.json").read_text())
    tree = Path(a.tree)
    syms = dict(elf_index(tree / "conker/build/conker.us.elf")[2])
    build = Path(a.gen).parent / "build"
    image, funcs, sizes = check_trace(build)
    syms.update(funcs)
    rows = ["name\ttype\troot\taddress"]
    for e in gen["state"]:
        if e["root"] not in syms:
            die("state entry %s: no symbol %s in the ELF" % (e["name"], e["root"]))
        rows.append("%s\t%s\t%s\t0x%08X" % (e["name"], e["type"], e["root"], syms[e["root"]]))
    (Path(a.gen).parent / "state.resolved.tsv").write_text("\n".join(rows) + "\n")
    hooked = check_relocations(tree / "conker/build/src", gen)
    check_types(gen, Path(a.gen).parent / "build/logs/trace.log")
    words = state_table(build / "state_tab.o", gen["state"], syms)
    if ORC_TAB + 4 * len(words) > ORC_TAB_END:
        die("the state table is %d bytes; its place is 0x%08X-0x%08X" % (4 * len(words), ORC_TAB, ORC_TAB_END))
    load = build / "load"
    load.mkdir(exist_ok=True)
    (load / "trace.bin").write_bytes(image)
    (load / "state_tab.bin").write_bytes(struct.pack(">%dI" % len(words), *words))
    guard = {}
    for name in GUARD_SYMBOLS:
        if name not in syms:
            die("no symbol %s in the ELF (the memory guard)" % name)
        guard[name] = syms[name]
    (load / "guard.json").write_text(json.dumps(guard))
    print("oracle: %d state symbols found in the ELF; %d call sites in %d functions have a wrapper; trace code %d "
          "bytes (%d of code) and %d bytes of statics in the upper RAM"
          % (len(gen["state"]), len(gen["sites"]), hooked, len(image), sizes[0], sizes[2]))


def patch_words(gen, trace_elf):
    """{vaddr: (old, new)} of the patch plan, with the wrappers' addresses from the linked trace code."""
    _, _, syms = elf_parts(trace_elf)
    where = {n: v for n, v, _, _, shndx in syms if n and shndx}
    out = {}
    for p in gen["patches"]:
        if "new" in p:
            out[p["vaddr"]] = (p["old"], p["new"])
            continue
        w = where.get(p["wrapper"])
        if w is None or not ORC_CODE + ORC_ALIAS <= w < ORC_CODE_END + ORC_ALIAS:
            die("%s: the wrapper %s is not in the trace code" % (p["what"], p["wrapper"]))
        if p["form"] == "word":
            new = w
        else:
            if (w ^ p["vaddr"]) & 0xF0000000:
                die("%s: a %s at 0x%08X cannot reach 0x%08X" % (p["what"], p["form"], p["vaddr"], w))
            new = (0x0C000000 if p["form"] == "jal" else 0x08000000) | (w >> 2 & 0x3FFFFFF)
        out[p["vaddr"]] = (p["old"], new)
    return out


def nm_symbols(lines):
    """{name: {addresses}} from the lines of nm (ADDRESS TYPE NAME)."""
    out = {}
    for line in lines:
        f = line.split()
        if len(f) == 3 and re.fullmatch(r"[0-9a-fA-F]{8}", f[0]):
            out.setdefault(f[2], set()).add(int(f[0], 16))
    return out


def elf_symbols(path):
    out = {}
    for name, value, _, _, shndx in elf_parts(path)[2]:
        if name and shndx:
            out.setdefault(name, set()).add(value)
    return out


def symbol_diff(us, ref):
    """The symbols that both define, and those whose addresses differ: (number in both, [(name, US, ref)])."""
    both = sorted(set(us) & set(ref))
    return len(both), [(n, sorted(us[n]), sorted(ref[n])) for n in both if us[n] != ref[n]]


def layout_check(us_elf, ref_elf, words):
    """The layout check of two ELFs: the same symbols at the same addresses, the same sections and program headers,
    and loaded bytes that differ only in the words of the patch plan, which hold its new values. Returns the
    number of symbols compared."""
    n, bad = symbol_diff(elf_symbols(us_elf), elf_symbols(ref_elf))
    if bad:
        die("the layout check: %d of %d symbols are not at their US address, the first: %s"
            % (len(bad), n, ", ".join("%s US %s, here %s" % (x, ["0x%08X" % v for v in u], ["0x%08X" % v for v in r])
                                      for x, u, r in bad[:5])))
    ud, us_secs, _ = elf_parts(us_elf)
    rd, ref_secs, _ = elf_parts(ref_elf)
    key = [(x["name"], x["type"], x["flags"], x["addr"], x["size"]) for x in us_secs]
    if key != [(x["name"], x["type"], x["flags"], x["addr"], x["size"]) for x in ref_secs]:
        die("the layout check: the sections differ from the US build's")
    phdrs = [d[struct.unpack_from(">I", d, 0x1C)[0]:][:32 * struct.unpack_from(">H", d, 0x2C)[0]] for d in (ud, rd)]
    if phdrs[0] != phdrs[1]:
        die("the layout check: the program headers differ from the US build's")
    changed = {}
    for u, r in zip(us_secs, ref_secs):
        if u["type"] != 1 or not u["flags"] & 2:
            continue
        a = ud[u["offset"]:u["offset"] + u["size"]]
        b = rd[r["offset"]:r["offset"] + r["size"]]
        for k in range(0, len(a), 4):
            if a[k:k + 4] != b[k:k + 4]:
                changed[u["addr"] + k] = (struct.unpack(">I", a[k:k + 4])[0], struct.unpack(">I", b[k:k + 4])[0])
    want = {v: ow for v, ow in words.items() if ow[0] != ow[1]}
    if changed != want:
        extra = sorted(set(changed) - set(want))
        miss = sorted(v for v in want if changed.get(v) != want[v])
        die("the layout check: changed words not in the patch plan %s; patch words not as planned %s"
            % (["0x%08X" % v for v in extra[:8]], ["0x%08X" % v for v in miss[:8]]))
    return n


ROM_BLOBS = {"header": ".header", "boot": ".boot", "init": ".init", "debugger": ".debugger"}


def rom_check(us_rom, rom, top_map, us_elf, words):
    """The test ROM against the US ROM: the same size, and differing words only in the compressed game segment
    (code and data, packed into a slot of fixed size), the header's checksum (n64crc.py) and the patched words of
    the segments that the ROM holds as they are. Returns the number of differing words."""
    a, b = us_rom.read_bytes(), rom.read_bytes()
    if len(a) != len(b):
        die("the test ROM is %d bytes, the US ROM %d" % (len(b), len(a)))
    blobs = {}  # name: (ROM start, size), from NAME_us_ROM_START and the size of build/assets/NAME.us.bin.o
    text = top_map.read_text()
    for m in re.finditer(r"^\s*\.data\s+0x[0-9a-f]+\s+0x([0-9a-f]+)\s+build/assets/(\w+)\.us(\.rzip)?\.bin\.o$", text, re.M):
        rom = re.search(r"^\s*0x([0-9a-f]+)\s+%s_us%s_ROM_START = " % (m.group(2), "_rzip" if m.group(3) else ""), text, re.M)
        if rom:
            blobs[m.group(2)] = (int(rom.group(1), 16), int(m.group(1), 16))
    if "game" not in blobs:
        die("the ROM check: no game segment in %s" % top_map)
    _, secs, _ = elf_parts(us_elf)
    by = {x["name"]: x for x in secs}
    allowed = {}
    for v, (old, new) in words.items():
        for blob, sec in ROM_BLOBS.items():
            x = by.get(sec)
            if x and blob in blobs:
                base = x["addr"]
                # init.us.bin holds .init and then .init_data: the offset counts from the start of .init
                d = by[".init_data"]
                if blob == "init" and d["addr"] <= v < d["addr"] + d["size"]:
                    off = x["size"] + v - d["addr"]
                elif base <= v < base + x["size"]:
                    off = v - base
                else:
                    continue
                at = blobs[blob][0] + off
                if struct.unpack_from(">I", a, at)[0] != old:
                    die("the ROM check: the US ROM does not hold 0x%08X at 0x%X (0x%08X)" % (old, at, v))
                allowed[at] = new
    g0, gn = blobs["game"]
    n = 0
    for k in range(0, len(a), 4):
        if a[k:k + 4] == b[k:k + 4]:
            continue
        n += 1
        if g0 <= k < g0 + gn or 0x10 <= k < 0x18:
            continue
        if allowed.get(k) != struct.unpack_from(">I", b, k)[0]:
            die("the ROM check: the word at 0x%X differs from the US ROM, and no patch explains it" % k)
    return n


def cmd_patch(a):
    gen = json.loads((Path(a.gen) / "gen.json").read_text())
    elf = Path(a.elf)
    data = bytearray(elf.read_bytes())
    index = elf_index(Path(a.us_elf))
    words = patch_words(gen, Path(a.trace))
    for v, (old, new) in sorted(words.items()):
        off, w = word_at(index, v)
        if w != old:
            die("the patch at 0x%08X: the US word is 0x%08X, the plan says 0x%08X" % (v, w, old))
        struct.pack_into(">I", data, off, new)
    elf.write_bytes(bytes(data))
    (Path(a.gen) / "words.json").write_text(json.dumps({"%08X" % v: ow for v, ow in sorted(words.items())}))
    n = layout_check(Path(a.us_elf), elf, words)
    print("oracle: %d words patched in place; the layout check: %d symbols at their US address, only the planned "
          "words differ" % (len(words), n))


def cmd_layout(a):
    if a.us_nm:
        n, bad = symbol_diff(nm_symbols(Path(a.us_nm).read_text().splitlines()),
                             nm_symbols(Path(a.nm).read_text().splitlines()))
        for name, u, r in bad[:10]:
            print("  %s: US %s, here %s" % (name, ["0x%08X" % v for v in u], ["0x%08X" % v for v in r]))
        print("oracle: the layout check: %d of %d symbols are not at their US address" % (len(bad), n))
        sys.exit(1 if bad else 0)
    words = {int(k, 16): tuple(v) for k, v in json.loads((Path(a.gen) / "words.json").read_text()).items()}
    n = layout_check(Path(a.us_elf), Path(a.elf), words)
    k = rom_check(Path(a.us_rom), Path(a.rom), Path(a.map), Path(a.us_elf), words)
    print("oracle: the layout check: %d symbols at their US address; the test ROM differs from the US ROM in %d "
          "words, all in the compressed game segment, the header checksum or the patch plan" % (n, k))


def line_map(base_text, tree_text):
    """{line of the edited copy: line of the original} for the lines that the edits kept."""
    m = {}
    sm = difflib.SequenceMatcher(None, base_text.splitlines(), tree_text.splitlines(), autojunk=False)
    for blk in sm.get_matching_blocks():
        for k in range(blk.size):
            m[blk.b + k + 1] = blk.a + k + 1
    return m


def cmd_stamp(a):
    """Prints what a build is made from: the commit, and the CRC32 of the uncommitted changes (git diff HEAD, then
    the path and the bytes of each untracked file that git does not ignore), 0 for a clean tree."""
    def git(*args):
        return subprocess.run(["git", "-C", a.repo] + list(args), capture_output=True, check=True).stdout
    commit = git("rev-parse", "HEAD").decode().strip()
    diff = git("diff", "HEAD", "--binary")
    crc = zlib.crc32(diff)
    untracked = [f for f in git("ls-files", "--others", "--exclude-standard", "-z").split(b"\0") if f]
    for f in untracked:
        path = Path(a.repo) / f.decode()
        crc = zlib.crc32(f + b"\0" + (path.read_bytes() if path.is_file() else b""), crc)
    print(json.dumps({"commit": commit, "diff_crc": crc if diff or untracked else 0}))


def cmd_pack(a):
    gen_data = (Path(a.gen) / "gen.json").read_bytes()
    stamp_data = Path(a.stamp).read_bytes()
    gen, stamp = json.loads(gen_data), json.loads(stamp_data)
    run = json.loads((Path(a.run) / "run.json").read_text())
    data = (Path(a.run) / "stream.bin").read_bytes()
    recipe = None
    if a.route:
        recipe = route.recording_recipe(a.route)
        if a.level != -1 or a.spawn != 0 or a.input:
            die("cannot combine a normal recipe with a level warp or separate input")
        if run.get("recipe_sha256") != route.recipe_sha256(recipe):
            die("run was recorded with a different recipe")
        if run.get("bytes") != len(data):
            die("raw stream byte count differs from capture")
        for key, content in (("stream_sha256", data), ("gen_sha256", gen_data), ("build_stamp_sha256", stamp_data)):
            if run.get(key) != hashlib.sha256(content).hexdigest():
                die(f"{key} differs from capture")
        if Path(a.out).exists() or Path(a.out).with_suffix(".manifest.json").exists():
            die("normal recording output already exists")
        a.input = ",".join(recipe["input"].get("holds", []))
    elif "recipe_sha256" in run:
        die("a normal-boot run requires its recipe")
    n = len(gen["state"])
    # the site table, and each site's code in this build: the file index << 16 | its line in the edited copy
    to_tree = {}
    for k, rel in enumerate(gen["files"], 1):
        m = line_map((Path(a.base) / rel).read_text(errors="replace"), (Path(a.tree) / rel).read_text(errors="replace"))
        to_tree[k] = {b: t for t, b in m.items()}
    entries = orc.generated_sites(gen, to_tree)
    index = {(site["call"], entries[i][3]): i for i, site in enumerate(gen["sites"])}
    table = [word for entry in entries for word in entry]
    words = struct.unpack("<%dI" % (len(data) // 4), data)
    records = orc.split_stream(words, n)
    out = [(orc.SITES, 0, table)]
    for kind, thread, payload in records:
        if kind in (orc.COUNT, orc.TIME):
            key = ("osGetCount" if kind == orc.COUNT else "osGetTime", payload[0])
            if key not in index:
                die("a call site that the site table does not have: 0x%08X" % payload[0])
            payload = [index[key]] + payload[1:]
        out.append((kind, thread, payload))
    out.append((orc.END, 0, [run["frames_run"], run["status"]]))
    commit = bytes.fromhex(stamp["commit"])
    header = {"status": run["status"], "game_version": 0, "scenario": 0 if a.level < 0 else 1,
              "level": a.level & 0xFFFFFFFF, "spawn": a.spawn, "frames_requested": a.frames,
              "frames_run": run["frames_run"], "input_crc": zlib.crc32(a.input.encode()),
              "state_crc": gen["state_crc"], "emu_mode": run["emumode"],
              "randomize_interrupt": run["randomize_interrupt"], "drops": run["drops"],
              "rom_crc": zlib.crc32(Path(a.rom).read_bytes()), "tree_diff_crc": stamp["diff_crc"],
              "code_crc": run.get("code_crc", 0),
              "site_count": len(gen["sites"])}
    if recipe:
        table = Path(a.code).with_name("state_tab.bin")
        header["state_table_crc"] = zlib.crc32(table.read_bytes())
        for field in ("rom_crc", "state_table_crc"):
            if run.get(field) != header[field]:
                die(f"{field} differs between the loaded image and the packing build")
        header["capture_version"] = orc.CAPTURE_VERSION
        header["scenario"] = orc.NORMAL
        header.update(orc.recipe_fields(run["recipe_sha256"]))
    for f in ("save_type", "count_per_op", "rdram_bytes", "sched_inframe_writes", "unhooked_init_calls", "mode",
              "replay_of_crc", "replay_error", "replay_error_at", "heap_alloc_failures", "sound_alloc_failures"):
        header[f] = run.get(f, 0)
    for i in range(5):
        header["build_commit%d" % i] = struct.unpack(">I", commit[4 * i:4 * i + 4])[0]
    types = [orc.TYPES[e["type"]] for e in gen["state"]]
    encoded = orc.encode(header, types, out)
    if not recipe or run["status"] != 0:
        Path(a.out).write_bytes(encoded)  # preserve the incomplete diagnostic when the emulator stopped early
    refusals_path = getattr(a, "heap_refusals", None)  # play_movie.py and the evidence tools build their Namespace
    try:
        decoded = orc.decode(encoded, allow_incomplete=True)
        if refusals_path is not None:
            orc.check_heap_refusals(Path(refusals_path).read_bytes(), decoded[0], decoded[2])
    except orc.FormatError as e:
        print("oracle: %s: %s" % (a.out, e))
        sys.exit(1)
    nstate = sum(1 for r in out if r[0] == orc.STATE)
    print("oracle: %s: %d records, %d logic frames, status %s" % (a.out, len(out), nstate,
                                                                   orc.STATUS.get(run["status"], run["status"])))
    built = zlib.crc32(Path(a.code).read_bytes())
    if header["code_crc"] != built:
        print("oracle: the trace code in the RAM at the end of the run (CRC32 0x%08X) is not the code that was "
              "built (0x%08X)" % (header["code_crc"], built))
        sys.exit(1)
    refusal = pack_refusal(run, header, refusals_path is not None)
    if refusal:
        if run.get("error"):
            print("oracle: %s" % run["error"])
        if not recipe or run["status"] != 0:
            print("oracle: %s is only a diagnostic, not a complete recording. The checks that refused it:" % a.out)
        else:
            print("oracle: no recording was written to %s. The checks that refused it:" % a.out)
        for reason in refusal:
            print("oracle:   %s" % reason)
        sys.exit(1)
    if recipe:
        try:
            manifest = route.recording_manifest(recipe, encoded, replay=header["mode"] == 1, decoded=decoded)
        except ValueError as error:
            die(str(error))
        with Path(a.out).open("xb") as recording:
            with Path(a.out).with_suffix(".manifest.json").open("x") as file:
                recording.write(encoded)
                file.write(json.dumps(manifest, indent=2) + "\n")


def pack_refusal(run, header, heap_listed=False):
    """The checks of cmd_pack that refuse a run, one line each with its count and its run.json field: the emulator's
    status, the trace records that the game dropped, and the calls of heap_alloc and audio_allocSoundState that
    returned NULL. An empty list when no check refuses the run. heap_listed: the run's heap refusal list passed
    orc.check_heap_refusals, so its heap_alloc failures are the listed ones and do not refuse it."""
    reasons = []
    if run["status"] != 0:
        reasons.append("the run ended with status %d, %s (status)" % (run["status"],
                                                                      orc.STATUS.get(run["status"], "unknown")))
    if run["drops"] != 0:
        reasons.append("the game dropped %d trace records (drops)" % run["drops"])
    if header["heap_alloc_failures"] and not heap_listed:
        reasons.append("%d heap allocations failed (heap_alloc_failures)" % header["heap_alloc_failures"])
    if header["sound_alloc_failures"]:
        reasons.append("%d sound-state allocations failed (sound_alloc_failures)" % header["sound_alloc_failures"])
    return reasons


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    g = sub.add_parser("gen")
    g.add_argument("--src", required=True)
    g.add_argument("--out", required=True)
    g.add_argument("--state", default=str(HERE / "state.us.tsv"))
    g.add_argument("--hooks", default=str(HERE / "hooks.tsv"))
    g.add_argument("--runtime", default=str(HERE / "oracle.c"))
    g.add_argument("--wrappers", default=str(HERE / "hooks.c"))
    g.add_argument("--elf", required=True)
    c = sub.add_parser("check")
    c.add_argument("--gen", required=True)
    c.add_argument("--tree", required=True)
    q = sub.add_parser("patch")
    for opt in ("--gen", "--elf", "--us-elf", "--trace"):
        q.add_argument(opt, required=True)
    y = sub.add_parser("layout")
    for opt in ("--gen", "--elf", "--us-elf", "--us-rom", "--rom", "--map", "--us-nm", "--nm"):
        y.add_argument(opt)
    p = sub.add_parser("pack")
    for opt in ("--gen", "--base", "--tree", "--run", "--stamp", "--out", "--rom", "--code"):
        p.add_argument(opt, required=True)
    p.add_argument("--route", help="the recipe actually used by orarun for normal boot")
    p.add_argument("--level", type=int, default=-1)
    p.add_argument("--spawn", type=int, default=0)
    p.add_argument("--frames", type=int, default=0)
    p.add_argument("--input", default="")
    p.add_argument("--heap-refusals", help="the run's heap refusal list (orc.py, HEAP_REFUSALS): accept the listed "
                   "heap_alloc failures, and only them")
    t = sub.add_parser("stamp")
    t.add_argument("--repo", required=True)
    a = ap.parse_args()
    {"gen": cmd_gen, "check": cmd_check, "pack": cmd_pack, "stamp": cmd_stamp, "patch": cmd_patch,
     "layout": cmd_layout}[a.cmd](a)


if __name__ == "__main__":
    main()
