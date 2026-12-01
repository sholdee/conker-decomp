#!/usr/bin/env python3
"""filter_auto_syms.py — drop splat auto-symbol entries that committed sources already define.

splat lists, in undefined_funcs_auto.txt / undefined_syms_auto.txt, symbols that its own asm references
but its symbol table lacks. For labels that a committed conker/src/*.s file defines with `glabel`, that
entry is an absolute linker-script assignment which overrides the real label: the bytes are the same,
but the ELF loses the function symbol (tools/accounting.py then cannot split there). The Makefile runs
this after every splat run so that every checkout links the same symbol set.

--version V works on another version's files (undefined_*_auto.V.txt, conker.V.ld, asm/V/) and counts
only the shared sources that its linker script links. For V it also defines the version-tagged address
names that V's asm references but nothing labels (see the end of this file).
"""
import re
from pathlib import Path

import subprocess
import sys
argv = sys.argv[1:]
VER = "us"
if "--version" in argv:
    i = argv.index("--version")
    VER = argv[i + 1]
    del argv[i:i + 2]
args = [a for a in argv if not a.startswith("--")]
M = Path(args[0]).resolve() if args else Path(__file__).resolve().parent.parent / "conker"
# per-version names (conker/Makefile): US keeps the original ones
LD = "conker.ld" if VER == "us" else f"conker.{VER}.ld"
AUTO = "auto" if VER == "us" else f"auto.{VER}"
BUILD = "build" if VER == "us" else f"build/{VER}"
ASM_DATA = "asm/data" if VER == "us" else f"asm/{VER}/data"
defs = set()
if "--linked" in argv:
    # Link-time mode (the Makefile runs it just before ld): the linker script names every linked
    # (object, section) pair, e.g. build/src/game_X.c.o(.rodata). A global that such a section
    # defines must not also get an absolute assignment, which would override it.
    ld_text = (M / LD).read_text()
    pairs = set(re.findall(r"(build/\S+?\.o)\((\.\w+)\)", ld_text))
    objs = sorted({o for o, _ in pairs if (M / o).exists()})
    want = {(o, sec) for o, sec in pairs}
    for i in range(0, len(objs), 400):
        out = subprocess.run(["mips-linux-gnu-objdump", "-t", "--special-syms", *objs[i:i + 400]], cwd=M, capture_output=True, text=True).stdout
        cur = None
        for line in out.splitlines():
            m = re.match(r"^(\S+\.o):\s+file format", line)
            if m:
                cur = m.group(1)
                continue
            m = re.match(r"^[0-9a-f]{8} g\s+\S*\s+(\.\w+)\s+[0-9a-f]{8}\s+(\S+)$", line)
            if m and cur and (cur, m.group(1)) in want:
                defs.add(m.group(2))
# labels in committed hand-written asm and in splat's generated data/bss files (both are linked)
ld = (M / LD).read_text() if (M / LD).exists() else ""
linked = [M / ASM_DATA / f for f in set(re.findall(rf"{BUILD}/{ASM_DATA}/([\w./]+\.s)\.o", ld))]
if VER == "us":   # (not another version's own hand-written files, src/<path>_<v>.s)
    src_s = [p for p in (M / "src").rglob("*.s") if not re.search(r"_(eu|debug|ects)\.s$", p.name)]
    src_c = list((M / "src").rglob("*.c"))
else:  # another version links only some of the shared sources (the others are its ROM's asm)
    src = [M / f for f in set(re.findall(rf"{BUILD}/(src/\S+?\.[cs])\.o", ld))]
    src_s, src_c = [p for p in src if p.suffix == ".s"], [p for p in src if p.suffix == ".c"]
for p in src_s + [q for q in linked if q.exists()]:
    defs |= set(re.findall(r"^\s*(?:glabel|dlabel|jlabel) (\w+)", p.read_text(errors="replace"), re.M))
for p in src_c:  # C function definitions
    defs |= set(re.findall(r"^[A-Za-z_][\w \*]*?\b(\w+)\s*\([^;{]*\)\s*\{", p.read_text(errors="replace"), re.M))
# hand-written definitions (aliases like `D_X = game_TEXT_END;`) win over splat's absolute guesses
for hand in (f"undefined_syms.{VER}.txt", f"undefined_funcs.{VER}.txt"):
    if (M / hand).exists():
        defs |= set(re.findall(r"^\s*(\.?\w+)\s*=", (M / hand).read_text(), re.M))
for name in (f"undefined_funcs_{AUTO}.txt", f"undefined_syms_{AUTO}.txt"):
    f = M / name
    if not f.exists():
        continue
    lines = f.read_text().splitlines(True)
    keep = [l for l in lines if not ((m := re.match(r"\s*(\.?\w+)\s*=", l)) and m.group(1) in defs)]
    if len(keep) != len(lines):
        f.write_text("".join(keep))
        print(f"{name}: dropped {len(lines) - len(keep)} entries defined by {'linked objects' if '--linked' in sys.argv else 'src'}")

if VER != "us" and "--linked" not in argv:
    # Another version's asm names an address that has no US name by the address itself, with a version
    # tag (D_eu_8002C05E, func_eu_15041140, a jump table's case label .Ldebug_1508D830). When that address is
    # inside an object that is shared C or hasm, nothing labels it, and splat does not list it either. The
    # name gives the address, so an absolute assignment is exact. Only the asm that the build links counts:
    # the files of the linker script, and the function files that the C copies of tools/unmatched.py
    # include (asm/<v>/matchings/ holds every function of every C object).
    tag = re.compile(rf"(?<![\w.])((?:D_|func_|jtbl_|\.L){VER}_([0-9A-F]{{8}}))\b")
    files = {M / f for f in re.findall(rf"{BUILD}/(asm/{VER}/[\w./]+\.s)\.o", ld)}
    for g in (M / BUILD / "gen").rglob("*.c") if (M / BUILD / "gen").exists() else []:
        files |= {M / f for f in re.findall(r'#pragma GLOBAL_ASM\("([^"]+)"\)', g.read_text())}
    refs, labels = {}, set()
    for p in sorted(files):
        if not p.exists():
            continue
        t = p.read_text(errors="replace")
        labels |= {a or b for a, b in re.findall(r"^\s*(?:glabel|dlabel|jlabel|\.globl)\s+([\w.]+)|^([\w.]+):", t, re.M)}
        for n, a in tag.findall(t):
            refs[n] = int(a, 16)
    f = M / f"undefined_syms_{AUTO}.txt"
    have = set(re.findall(r"^\s*([\w.]+)\s*=", f.read_text(), re.M)) if f.exists() else set()
    add = sorted(n for n in refs if n not in labels and n not in have and n not in defs)
    if add:
        with open(f, "a") as out:
            out.write("".join(f"{n} = 0x{refs[n]:08X};\n" for n in add))
        print(f"{f.name}: added {len(add)} tagged names that the asm references inside shared objects")
