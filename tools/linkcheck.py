#!/usr/bin/env python3
"""linkcheck.py — check that the linked ELF is fully linked (run after a build).

    linkcheck.py [CONKER_DIR] [--version us|eu|debug] [--list]
    linkcheck.py --check-allow FILE     only read FILE as an allow-list (its row form; no build needed)

1. Address names: every symbol named for an address (D_XXXXXXXX, func_XXXXXXXX, jtbl_XXXXXXXX) must
   be at that address. The ROM sha1 cannot see .bss, so this catches a misplaced bss label.
2. Pinned addresses: an absolute (SHN_ABS) symbol whose value falls inside a linked section (code,
   data, rodata or bss) pins that address. It would not move with its section. The goal is zero.
   Absolute symbols outside every section (hardware registers, fixed RAM regions, ROM offsets) are
   counted separately; they are part of the memory map, not of any object.
   IPL3 loads ROM offset X to 0x80000000 + X, and the TLB shows the same bytes at 0x10000000 + X, so
   init and init_data each have other views (TLB, KSEG0, KSEG1). An absolute symbol in another view of
   one of them is pinned too: the boot code jumps to init code through its KSEG0 alias before the TLB
   is set up.
Exit status 1 if a name is at the wrong address or any address is pinned.
"""
import collections, re, struct, subprocess, sys
from pathlib import Path

VERSION = "us"


def addr_name(version):
    """An address name of VERSION: US names are untagged (D_XXXXXXXX); another version's own symbols carry its
    tag (D_debug_XXXXXXXX). There an untagged name is a shared symbol's US name, at another address."""
    tag = "" if version == "us" else version + "_"
    return re.compile(r"^(?:D|func|jtbl)_%s([0-9A-F]{8})$" % tag)


def build_dir(conker):
    return conker / "build" if VERSION == "us" else conker / "build" / VERSION


def ld_script(conker):
    """The linker script that the build used (its object paths are relative to CONKER_DIR)."""
    return (conker / "conker.ld") if VERSION == "us" else (build_dir(conker) / f"conker.{VERSION}.ld")


def read_symbols(elf):
    try:
        out = subprocess.run(["mips-linux-gnu-readelf", "-W", "-s", "-S", str(elf)], capture_output=True, text=True)
    except FileNotFoundError:  # on the host the toolchain lives in the container
        out = None
    if out is None or out.returncode:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import mw
        out = mw.run(f"mips-linux-gnu-readelf -W -s -S {elf}", Path(elf).parent)
    text = out.stdout
    secs = []
    for m in re.finditer(r"^\s*\[\s*\d+\]\s+(\S+)\s+(\S+)\s+([0-9a-f]{8})\s+[0-9a-f]+\s+([0-9a-f]+)\s+\S+\s+(\S*)", text, re.M):
        name, typ, addr, size, flags = m.groups()
        # .header and .boot are ROM blobs with placeholder addresses (0x0-0x1000; IPL3 runs at
        # 0xA4000040): small numbers there (asset ids, sizes) are constants, not pinned addresses
        if "A" in flags and int(size, 16) and name not in (".header", ".boot"):
            secs.append((int(addr, 16), int(addr, 16) + int(size, 16), name))
    syms = []
    for m in re.finditer(r"^\s*\d+:\s+([0-9a-f]{8})\s+\d+\s+(\w+)\s+(\w+)\s+\w+\s+(\w+)\s+(\S+)$", text, re.M):
        value, typ, bind, ndx, name = m.groups()
        syms.append((name, int(value, 16), ndx))
    return secs, syms


LINKER_MADE = re.compile(r"_(ROM_START|ROM_END|VRAM|VRAM_END|DATA_START|DATA_END|DATA_SIZE|TEXT_START|TEXT_END|TEXT_SIZE|"
                         r"BSS_START|BSS_END|BSS_SIZE|RODATA_START|RODATA_END|RODATA_SIZE)$|^_binary_|\.o$|\.c$|\.s$")


def referenced(conker):
    """Every symbol that a relocation in a LINKED object refers to. Objects come from the linker
    script, so stale objects left in build/ are ignored. Relocations, not `nm -u`, because IDO -g3
    writes every declared extern into each object's symbol table even when nothing uses it."""
    ld = ld_script(conker).read_text()
    objs = sorted(set(re.findall(r"(build/\S+?\.o)\(", ld)))
    objs = [o for o in objs if (conker / o).exists()]
    cmd = "mips-linux-gnu-objdump -r " + " ".join(objs)
    try:
        out = subprocess.run(cmd, shell=True, cwd=conker, capture_output=True, text=True)
    except FileNotFoundError:
        out = None
    if out is None or out.returncode or not out.stdout:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import mw
        out = mw.run(cmd, conker, timeout=1800)
    names = set()
    for line in out.stdout.splitlines():
        m = re.match(r"^[0-9a-f]{8}\s+R_MIPS_\w+\s+([^\s+]+)", line)
        if m:
            names.add(m.group(1))
    return names


def unrelocated_jumps(conker):
    """5. Absolute jumps (`jal`/`j`) in linked code without an R_MIPS_26 relocation. Such a jump is a
    raw instruction word (for example `.word 0x0D42A9DE` in hand-written asm): it matches the ROM, but
    it keeps its old target when the code moves, so the build is no longer shiftable."""
    ld = ld_script(conker).read_text()
    objs = sorted(set(re.findall(r"(build/\S+?\.o)\(\.text\)", ld)))
    objs = [o for o in objs if (conker / o).exists()]
    cmd = "mips-linux-gnu-objdump -dr --no-show-raw-insn -j .text " + " ".join(objs)
    try:
        out = subprocess.run(cmd, shell=True, cwd=conker, capture_output=True, text=True)
    except FileNotFoundError:
        out = None
    if out is None or out.returncode or not out.stdout:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import mw
        out = mw.run(cmd, conker, timeout=1800)
    bad, obj, pending = [], None, None
    for line in out.stdout.splitlines():
        m = re.match(r"^(\S+\.o):\s+file format", line)
        if m:
            obj = m.group(1)
            continue
        if pending:
            if not re.match(rf"^\s+{pending[0]}: R_MIPS_26\b", line):
                bad.append(f"{obj} +0x{pending[0]}: {pending[1]} without a relocation")
            pending = None
        m = re.match(r"^\s+([0-9a-f]+):\s+(jal|j)\s+(\S+)", line)
        if m:
            pending = (m.group(1), f"{m.group(2)} {m.group(3)}")
    return bad


def objdump(conker, flags, objs):
    """objdump output for many objects (in batches), on the host or in the toolchain container."""
    out = []
    for i in range(0, len(objs), 300):
        cmd = f"mips-linux-gnu-objdump {flags} " + " ".join(objs[i:i + 300])
        try:
            r = subprocess.run(cmd, shell=True, cwd=conker, capture_output=True, text=True)
        except FileNotFoundError:
            r = None
        if r is None or (r.returncode and not r.stdout):
            sys.path.insert(0, str(Path(__file__).resolve().parent))
            import mw
            r = mw.run(cmd, conker, timeout=1800)
        out.append(r.stdout)
    return "\n".join(out)


ALLOW_VERSIONS = ("us", "eu", "debug", "ects")
ALLOW_ROW = re.compile(r"^(\w+)\t0x([0-9A-F]{8})\t0x([0-9A-F]{8})\t(\S.*)$")


def parse_allowed(text, where="linkcheck_allow.tsv"):
    """{(version, address): (value, reason)} of the rows of an allow-list: `VERSION<TAB>ADDRESS<TAB>VALUE<TAB>REASON`,
    the address and the value as 0x and eight upper-case hex digits. The address is the word's own: its address
    in the linked build of that version (vram), for a code row the address of the `lui`. Nothing names the
    object that holds the word, so a row stays true when the word moves from extracted asm to C. A row in any
    other form, an unknown version, an empty reason or an address twice is an error (SystemExit), so a row
    in the old object form (`build/...o<TAB>.data<TAB>OFFSET...`) cannot pass unnoticed."""
    allowed, bad = {}, []
    for number, line in enumerate(text.splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        m = ALLOW_ROW.match(line)
        if not m or m.group(1) not in ALLOW_VERSIONS:
            bad.append(f"{where}:{number}: expected VERSION<TAB>0xADDRESS<TAB>0xVALUE<TAB>REASON (VERSION one of "
                       f"{', '.join(ALLOW_VERSIONS)}; eight upper-case hex digits), found {line!r}")
            continue
        key = (m.group(1), int(m.group(2), 16))
        if key in allowed:
            bad.append(f"{where}:{number}: {m.group(1)} 0x{key[1]:08X} is listed twice")
        allowed[key] = (int(m.group(3), 16), m.group(4))
    if bad:
        raise SystemExit("linkcheck: bad allow-list rows:\n  " + "\n  ".join(bad))
    return allowed


def load_allowed():
    """The reviewed words of this version that look like addresses but are not ({address: value}), from
    linkcheck_allow.tsv in this script's own directory, so CI uses the trusted copy."""
    allow_file = Path(__file__).resolve().parent / "linkcheck_allow.tsv"
    rows = parse_allowed(allow_file.read_text()) if allow_file.exists() else {}
    return {addr: value for (ver, addr), (value, _) in rows.items() if ver == VERSION}


def section_addresses(conker):
    """{(object, section): address} of every input section in the inner link's map (conker.<v>.map), so that a
    word at an offset of an object's section has its linked address (the sections read here, .text, .data and
    .rodata, have short names, so ld writes each on one line with its address, size and object)."""
    text = (build_dir(conker) / f"conker.{VERSION}.map").read_text()
    # the memory map proper: the discarded input sections, listed before it at 0, have no address
    text = text[text.find("\nLinker script and memory map"):]
    out = {}
    for m in re.finditer(r"^ (\.\w+)\s+0x([0-9a-f]+)\s+0x[0-9a-f]+\s+(build/\S+\.o)$", text, re.M):
        out.setdefault((m.group(3), m.group(1)), int(m.group(2), 16))
    return out


class Allowed:
    """The allow-list of this version, looked up by a word's linked address. `used` collects the addresses that
    matched, so main() can report the rows that nothing needs any more."""

    def __init__(self, conker):
        self.rows = load_allowed()
        self.base = section_addresses(conker)
        self.used = set()

    def address(self, obj, sec, off):
        base = self.base.get((obj, sec))
        return None if base is None else base + off

    def covers(self, obj, sec, off, value):
        """True if a row gives this word (by its address) with this value."""
        addr = self.address(obj, sec, off)
        if addr is not None and self.rows.get(addr) == value:
            self.used.add(addr)
            return True
        return False

    def describe(self, obj, sec, off, value):
        """The word's address for a message, and the row that would list it."""
        addr = self.address(obj, sec, off)
        if addr is None:
            return ""
        note = f" [{VERSION}\t0x{addr:08X}\t0x{value:08X}\t<reason>]"
        if addr in self.rows:
            note += f" (the allow-list row at 0x{addr:08X} gives 0x{self.rows[addr]:08X})"
        return note


def raw_data_pointers(conker, starts, inside, allowed):
    """4. Raw pointers: a word in the .data or .rodata of any linked object (C, hand-written asm or splat's
    data files) whose value lies inside a linked section but has no relocation is a pointer written as a
    number. Words that are data although they look like addresses are listed in tools/linkcheck_allow.tsv
    (version, the word's address, value, reason), which CI reads from the trusted checkout. It would not move
    with its target. In C, write the symbol; in asm, write it by name (for splat's files, register the target
    in symbol_addrs.us.txt)."""
    ld = ld_script(conker).read_text()
    # build/assets/ are ROM blobs (IPL3, microcode), not code data
    objs = sorted({o for o, sec in re.findall(r"(build/\S+?\.o)\((\.\w+)\)", ld)
                   if sec in (".data", ".rodata") and not re.match(r"build/(\w+/)?assets/", o) and (conker / o).exists()})
    relocs = collections.defaultdict(set)   # (object, section) -> offsets with a relocation
    cur = sec = None
    for line in objdump(conker, "-r -j .data -j .rodata", objs).splitlines():
        m = re.match(r"^(\S+\.o):\s+file format", line)
        if m:
            cur = m.group(1)
            continue
        m = re.match(r"^RELOCATION RECORDS FOR \[(\.\w+)\]", line)
        if m:
            sec = m.group(1)
            continue
        m = re.match(r"^([0-9a-f]{8})\s+R_MIPS_", line)
        if m and cur:
            relocs[(cur, sec)].add(int(m.group(1), 16))
    raw = []
    cur = sec = None
    for line in objdump(conker, "-s -j .data -j .rodata", objs).splitlines():
        m = re.match(r"^(\S+\.o):\s+file format", line)
        if m:
            cur = m.group(1)
            continue
        m = re.match(r"^Contents of section (\.\w+):", line)
        if m:
            sec = m.group(1)
            continue
        m = re.match(r"^ ([0-9a-f]{4,8}) ((?:[0-9a-f]{2,8} ?){1,4})", line)
        if not (m and cur):
            continue
        base = int(m.group(1), 16)
        for k, word in enumerate(m.group(2).split()):
            off = base + 4 * k
            if len(word) == 8 and off % 4 == 0 and off not in relocs[(cur, sec)]:
                v = int(word, 16)
                if inside(v) and not allowed.covers(cur, sec, off, v):
                    raw.append(f"{cur}({sec}) +0x{off:X}: 0x{v:08X} points into {inside(v)}"
                               + (f" ({starts[v]})" if v in starts else "") + allowed.describe(cur, sec, off, v))
    return raw


def raw_code_addresses(conker, inside, allowed):
    """5. Addresses built from numbers in code: a lui with no relocation, combined by a following
    addiu/ori/load/store on the same register (also with no relocation) into a value inside a linked
    section. In hand-written asm, write %hi/%lo(symbol); reviewed exceptions are in linkcheck_allow.tsv."""
    ld = ld_script(conker).read_text()
    objs = sorted({o for o, sec in re.findall(r"(build/\S+?\.o)\((\.\w+)\)", ld)
                   if sec == ".text" and not re.match(r"build/(\w+/)?assets/", o) and (conker / o).exists()})
    out, found = objdump(conker, "-dr --no-show-raw-insn -j .text", objs), []
    cur, ins = None, []

    def scan():
        for i, (off, op, args, rel) in enumerate(ins):
            if op != "lui" or rel:
                continue
            m = re.match(r"(\w+),(0x[0-9a-f]+|\d+)$", args)
            if not m:
                continue
            reg, hi = m.group(1), int(m.group(2), 0)
            for off2, op2, args2, rel2 in ins[i + 1:i + 9]:
                lo = None
                m2 = re.match(r"(\w+),(\w+),(-?(?:0x[0-9a-f]+|\d+))$", args2)
                if op2 in ("addiu", "ori") and m2 and m2.group(2) == reg:
                    lo = int(m2.group(3), 0)
                m3 = re.match(r"\$?(\w+),(-?(?:0x[0-9a-f]+|\d+))\((\w+)\)$", args2)
                if m3 and m3.group(3) == reg:
                    lo = int(m3.group(2), 0)
                if lo is not None:
                    if not rel2:
                        v = ((hi << 16) + (lo if op2 != "ori" else lo & 0xFFFF)) & 0xFFFFFFFF
                        if inside(v) and not allowed.covers(cur, ".text", off, v):
                            found.append(f"{cur}(.text) +0x{off:X}: lui/{op2} build 0x{v:08X} inside {inside(v)}"
                                         + allowed.describe(cur, ".text", off, v))
                    break
                if args2.startswith(reg + ","):
                    break  # the register is overwritten
    for line in out.splitlines():
        m = re.match(r"^(\S+\.o):\s+file format", line)
        if m:
            if cur:
                scan()
            cur, ins = m.group(1), []
            continue
        m = re.match(r"^\s+([0-9a-f]+):\s+(\S+)\s*(\S*)", line)
        if m and cur:
            ins.append([int(m.group(1), 16), m.group(2), m.group(3).replace("$", ""), False])
            continue
        if re.match(r"^\s+[0-9a-f]+: R_MIPS_", line) and ins:
            ins[-1][3] = True
    if cur:
        scan()
    return found


def main():
    global VERSION
    argv = sys.argv[1:]
    if argv[:1] == ["--check-allow"]:
        # CI reads the base branch's list, so a change's own copy is never read by the run that gates it; this
        # mode lets the gate check its form, so a row in the wrong form cannot land and break the next runs
        if len(argv) != 2:
            sys.exit("linkcheck: --check-allow FILE")
        rows = parse_allowed(Path(argv[1]).read_text(), argv[1])
        print(f"{argv[1]}: {len(rows)} rows in the address form")
        return
    if "--version" in argv:
        i = argv.index("--version")
        VERSION = argv[i + 1] if i + 1 < len(argv) else ""
        del argv[i:i + 2]
        if VERSION not in ("us", "eu", "debug"):
            sys.exit("linkcheck: --version is us, eu or debug")
    args = [a for a in argv if not a.startswith("--")]
    conker = Path(args[0]) if args else Path(__file__).resolve().parent.parent / "conker"
    elf = build_dir(conker) / f"conker.{VERSION}.elf"
    if not elf.exists():
        sys.exit(f"{elf}: not built")
    secs, syms = read_symbols(elf)
    if not syms:
        sys.exit("no symbols read from the ELF")
    secs.sort()
    used = referenced(conker)

    # the other views of the sections that IPL3 loads at 0x80000000 + ROM offset (see the docstring)
    views = []
    for lo, hi, name in secs:
        if name == ".init" or name.startswith(".init_data"):
            base = lo & 0xF0000000
            for other in (0x10000000, 0x80000000, 0xA0000000):
                if other != base:
                    views.append((lo - base + other, hi - base + other, f"{name} ({other >> 28:X}xxxxxxx view)"))

    def inside(v):
        return next((s[2] for s in secs + views if s[0] <= v < s[1]), None)

    # A hand-written definition such as `rspbootTextStart = D_800290D0 - 0x70000000;` is derived from a linked
    # symbol, so it moves with it. ld marks it ABS (it is assigned outside a section), but it is not pinned.
    # A derived definition inside a linked section must be a plain alias of a symbol (`a = b;`) or an offset from
    # a variable or function that a linked section defines (`D_eu_X = gSettings + 20;`: an element or a field,
    # which moves with it). An offset from a section boundary or another linker-made or absolute symbol
    # (`f = init_TEXT_START + 0x2BD0;`) pins the address relative to it.
    in_section = {n for n, v, ndx in syms if ndx not in ("ABS", "UND")}
    derived, offset_defs = set(), set()
    for hand in (f"undefined_syms.{VERSION}.txt", f"undefined_funcs.{VERSION}.txt"):
        if (conker / hand).exists():
            text = re.sub(r"/\*.*?\*/", "", (conker / hand).read_text(), flags=re.S)
            for m in re.finditer(r"^\s*(\w+)\s*=\s*([^;]+);", text, re.M):
                if re.search(r"[A-Za-z_]\w*", re.sub(r"\b0x[0-9A-Fa-f]+\b", "", m.group(2))):
                    derived.add(m.group(1))
                    if not re.fullmatch(r"\s*[A-Za-z_]\w*\s*", m.group(2)):
                        base = re.match(r"\s*\(?\s*([A-Za-z_]\w*)", m.group(2))
                        member = re.fullmatch(r"\s*[A-Za-z_]\w*\s*[-+]\s*(0x[0-9A-Fa-f]+|\d+)\s*", m.group(2))
                        if not (member and base and base.group(1) in in_section and not LINKER_MADE.search(base.group(1))):
                            offset_defs.add(m.group(1))
    real_secs = list(secs)
    wrong, pinned, fixed = [], {}, 0
    seen = set()
    for name, value, ndx in syms:
        if (name, value) in seen:
            continue
        seen.add((name, value))
        m = addr_name(VERSION).match(name)
        if m and int(m.group(1), 16) != value:
            wrong.append(f"{name} is at 0x{value:08X}")
        if name in offset_defs and any(lo <= value < hi for lo, hi, _ in real_secs):
            pinned.setdefault(inside(value), []).append(name)
        if ndx == "ABS" and name in used and not LINKER_MADE.search(name) and name not in derived:
            sec = inside(value)
            if sec:
                pinned.setdefault(sec, []).append(name)
            else:
                fixed += 1
    # 4. Raw pointers: a data word in a linked asm data file that equals a symbol's start address is a
    #    pointer written as a number, so it would not move with its target (the relocation check above
    #    cannot see it). Register the target in symbol_addrs.us.txt so splat writes it by name.
    starts = {}
    for name, value, ndx in syms:
        if ndx not in ("ABS", "UND") and not name.startswith("$") and inside(value):
            starts.setdefault(value, name)
    allowed = Allowed(conker)
    raw = raw_data_pointers(conker, starts, inside, allowed)
    for r in raw if "--list" in sys.argv else raw[:20]:
        print("RAW POINTER:", r)
    print(f"raw pointers in linked data: {len(raw)}")
    wrong += raw
    code = raw_code_addresses(conker, inside, allowed)
    for c in code if "--list" in sys.argv else code[:20]:
        print("RAW ADDRESS IN CODE:", c)
    print(f"addresses built from numbers in code: {len(code)}")
    wrong += code
    jumps = unrelocated_jumps(conker)
    for j in jumps if "--list" in sys.argv else jumps[:20]:
        print("RAW JUMP:", j)
    print(f"absolute jumps without a relocation: {len(jumps)}")
    wrong += jumps
    # rows that no word needs any more (the word became a symbol, or its code is gone): not an error, because CI
    # reads the base branch's list, so the change that makes a row unused cannot remove it in the same run
    unused = sorted(set(allowed.rows) - allowed.used)
    for addr in unused:
        print(f"NOTE: unused allow-list row: {VERSION}\t0x{addr:08X}\t0x{allowed.rows[addr]:08X} (remove it)")
    print(f"allow-list rows of {VERSION}: {len(allowed.rows)}, used: {len(allowed.used)}")
    # 3. ROM layout: the code's fixed ROM offsets must equal where the outer link put the segments
    #    (the game segment has a reserved size, so this holds unless a reservation overflows)
    #    (the code names keep "us" in every version; the outer link names them per version). The microcode
    #    block is the outer link's first segment after init (US _2D4B0, EU _2D810, debug D2B0, whose font is
    #    inside it, not a segment of its own)
    outer_map = conker.parent / "build" / f"conker.{VERSION}.map"
    outer_text = outer_map.read_text() if outer_map.exists() else ""
    after_init = re.search(rf"init_{VERSION}_ROM_START = __romPos.*?\s(\w+)_ROM_START = __romPos", outer_text, re.S)
    layout = {"game_us_rzip_ROM_START": f"game_{VERSION}_rzip_ROM_START",
              "debugger_us_ROM_START": f"debugger_{VERSION}_ROM_START",
              "compressed_ROM_START": "compressed_ROM_START",
              "ucode_ROM_START": (after_init.group(1) + "_ROM_START") if after_init else "_2D4B0_ROM_START",
              "assets_offsets_table_ROM_START": "assets_offsets_table_ROM_START",
              "font_ROM_START": "font_ROM_START"}
    layout_wrong = []  # reported on their own: in a shifted build the address names above are all "wrong" and hide them
    if outer_map.exists():
        outer = {m.group(2): int(m.group(1), 16) for m in
                 re.finditer(r"^\s+0x([0-9a-f]+)\s+(\w+_ROM_START) = __romPos", outer_text, re.M)}
        inner = {n: v for n, v, _ in syms}
        for code_name, link_name in layout.items():
            if code_name in inner and link_name in outer and inner[code_name] != outer[link_name]:
                layout_wrong.append(f"{code_name} is 0x{inner[code_name]:X} but the ROM has {link_name} at 0x{outer[link_name]:X}")
        for w in layout_wrong:
            print("ROM LAYOUT:", w)
        print(f"ROM layout constants checked against the outer link: {sum(1 for c, l in layout.items() if c in inner and l in outer)}"
              f", wrong: {len(layout_wrong)}")
    for w in wrong[:50]:
        print("WRONG ADDRESS:", w)
    total = sum(len(v) for v in pinned.values())
    print(f"pinned addresses inside linked sections: {total}")
    for sec, names in sorted(pinned.items(), key=lambda kv: -len(kv[1])):
        print(f"  {sec:12s} {len(names):6d}  e.g. {', '.join(names[:4])}")
        if "--list" in sys.argv:
            print("    " + " ".join(names))
    print(f"referenced absolute symbols outside every section (memory map): {fixed}")
    print(f"address-named symbols at the wrong address: {len(wrong)}")
    if total:
        print("NOT FULLY LINKED: the pinned addresses above must be reached through their sections")
    sys.exit(1 if wrong or layout_wrong or total else 0)


if __name__ == "__main__":
    main()
