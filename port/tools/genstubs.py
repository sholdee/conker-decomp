#!/usr/bin/env python3
"""Write the trap stubs of the port's game program: one for each symbol that game code uses and that nothing
defines yet (an SDK function, hand-written assembly, data that the matching build takes from the ROM).

    genstubs.py OUTDIR --layout LAYOUT.ld --lib PORTLIB.a [--lib ...] [--asm-root DIR] [--m64] [--window-base H] -- GAMEOBJ...

A symbol is needed when a game object refers to it and no game object, no port library and no assignment of
LAYOUT.ld defines it. The compiler's and the sanitizers' runtime names are left to the host (RUNTIME).

- A symbol that game code calls (an R_386_PC32 or R_386_PLT32 relocation, or R_X86_64_PLT32 in the 64-bit build,
  whose R_X86_64_PC32 also reaches data) gets a function stub in
  OUTDIR/stubs.c. The stub calls port_trapStub(NAME), which prints the name and aborts. It never returns.
- Any other symbol is data, or a function that game code only takes the address of. It gets an address in the
  trap range (OUTDIR/stubs.ld, a linker script that only assigns symbols): one 4 KiB slot each from
  PORT_TRAP_BASE. The platform maps the range with no access, so a read, a write or a call faults, and the
  fault handler prints the name of the slot (the table port_dataStubNames in stubs.c).

A needed symbol (of game code, or of a C version in the libraries) that a hand-written .s file under --asm-root
puts in .bss (a `glabel` followed by `.space`) is
not a stub: it is zeroed storage, as the N64's boot clears it. The labels keep their N64 layout: each run of labels
whose N64 addresses follow one another with no gap (the `/* 800D35E0 */` comments; a run can cross .s files, and
the .balign padding at the end of a file stays in its run) is one zeroed array of stubs.c, and stubs.ld places each
needed label of the run at its offset in it. So game code that reaches one label through another, as
`gFrustumSlopeY` (`(&gCullVtxFlags)[-1]`) and `((u8 *)&gFrustumSlopeX)[-4]` do, reaches the storage that the N64
has there. A label that something else defines keeps its bytes in the array, unused. The files of other versions
(_debug, _eu, _ects) are skipped. With --m64 the four pointer labels in WIDE64 get separate 8-byte slots.
Their original words stay unused so that the offsets of other labels stay the same.

With --coff (the Windows build, phase 7) the objects are COFF. llvm-nm and llvm-objdump read them. A call is an
IMAGE_REL_AMD64_REL32 relocation to the name: Clang reaches external data through a `.refptr.NAME` pointer, so a
REL32 relocation to the name itself is a call. PE has no linker scripts, so the assignments of stubs.ld also go
into stubs.c as assembler `.set` lines (an offset from an array works there, in the unit that defines the array).
stubs.ld is still written, for genstubs' readers.

OUTDIR/stubs.txt lists every stub, one `function NAME` or `data NAME` line, sorted. Its length is a progress
figure: the port is complete when it is empty. The list is a build output, not a tracked file.

With --rom-data, a data symbol that the matching build takes from the ROM is not a stub: it is linked at its N64
address, and OUTDIR/romdata_tab.c is the table that port/src/data/romdata.c loads (romdata.py). OUTDIR/romdata.txt
lists each such object (`rom NAME SOURCE+OFFSET VRAM SIZE SIZE-SOURCE`) and the reason for each other data stub.

With --window-base H (the macOS layout, port/include/port/memory.h) the trap slots and the ROM data symbols of
stubs.ld are at H plus their 32-bit address. romdata_tab.c and romdata.txt keep the 32-bit addresses.
"""
import argparse

import romdata
import re
import subprocess
import sys
from pathlib import Path

PORT_TRAP_BASE = 0x70000000  # port/include/port/memory.h
SLOT = 0x1000
RUNTIME = re.compile(r"^(__asan|__ubsan|__sanitizer|__lsan|__stack_chk|__x86\.get_pc_thunk|_GLOBAL_OFFSET_TABLE_"
                     r"|__(?:u?div|u?mod|udivmod|divmod|mul|ashl|ashr|lshr|fix|fixuns|float|floatun|pop|clz|ctz)"
                     r"[a-z]*[sdt]i\d|memset$|memmove$|sqrtf$)")
CALL_RELOCS = ("R_386_PC32", "R_386_PLT32", "R_X86_64_PLT32")
# --coff: the runtime names of the MinGW target (the stack probe, the start code) and the data pointers of Clang.
COFF_CALL_RELOCS = ("IMAGE_REL_AMD64_REL32",)
COFF_RUNTIME = re.compile(r"^(_{1,3}chkstk(_ms)?$|__main$|\.refptr\.|__imp_|__ImageBase$)")
TOOLS = {"nm": "nm", "objdump": "objdump"}


def nm(path, defined):
    out = subprocess.run([TOOLS["nm"], "-P", "-A", str(path)], capture_output=True, text=True, check=True).stdout
    names = set()
    for line in out.splitlines():
        parts = line.split()
        if len(parts) < 3:
            continue
        name, kind = parts[1], parts[2]
        if (kind == "U") != defined:
            names.add(name)
    return names


def layout_names(path):
    return set(re.findall(r"^\s*([A-Za-z_]\w*)\s*=", Path(path).read_text(), re.M))


def called(objs):
    names = set()
    for chunk in range(0, len(objs), 200):
        out = subprocess.run([TOOLS["objdump"], "-r"] + [str(o) for o in objs[chunk:chunk + 200]],
                             capture_output=True, text=True, check=True).stdout
        for line in out.splitlines():
            parts = line.split()
            if len(parts) == 3 and parts[1] in CALL_RELOCS + (COFF_CALL_RELOCS if TOOLS["nm"] != "nm" else ()):
                names.add(parts[2].split("-")[0].split("+")[0])
    return names


VERSION_SUFFIX = re.compile(r"_(debug|eu|ects)\.s$")

# A 64-bit store to any of these four-byte labels can overwrite the next word of the run.
WIDE64 = {"gShadowFaceFlags", "gShadowFaceFlagsEnd", "gShadowFaceTris", "gShadowFaceBitsEnd"}


def asm_bss(root):
    """The .bss labels of the US .s files under root: {label: (N64 address, size, file)}. The size runs from the
    label to the next label of the file, or to the end of its .bss with the .balign padding."""
    labels = {}
    for f in sorted(root.rglob("*.s")):
        if VERSION_SUFFIX.search(f.name):
            continue
        section, label, end = None, None, None
        for line in f.read_text(errors="replace").splitlines():
            m = re.match(r"\s*\.section\s+([^\s,]+)", line)
            if m:
                section, label = m.group(1), None
                continue
            m = re.match(r"\s*glabel\s+(\w+)", line)
            if m:
                label = m.group(1) if section == ".bss" else None
                continue
            m = re.match(r"\s*/\*\s*([0-9A-Fa-f]{8})\s*\*/\s*\.space\s+(0x[0-9A-Fa-f]+|\d+)", line)
            if m and section == ".bss":
                addr, size = int(m.group(1), 16), int(m.group(2), 0)
                if label and label not in labels:
                    labels[label] = [addr, 0, f]
                if label:
                    labels[label][1] = addr + size - labels[label][0]
                end = (f, addr + size)
                continue
            m = re.match(r"\s*\.balign\s+(\d+)", line)
            if m and section == ".bss" and end and end[0] == f:
                last = max((v for v in labels.values() if v[2] == f), key=lambda v: v[0])
                align = int(m.group(1))
                last[1] = (last[0] + last[1] + align - 1) // align * align - last[0]
    return {k: tuple(v) for k, v in labels.items() if v[1] > 0}


def bss_runs(labels):
    """The runs of labels whose N64 addresses follow one another with no gap: [[(label, address, size), ...]]."""
    runs = []
    for name, (addr, size, _) in sorted(labels.items(), key=lambda kv: kv[1][0]):
        if runs and runs[-1][-1][1] + runs[-1][-1][2] == addr:
            runs[-1].append((name, addr, size))
        else:
            runs.append([(name, addr, size)])
    return runs


def main():
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("outdir", type=Path)
    ap.add_argument("--layout", type=Path, action="append", default=[])
    ap.add_argument("--lib", type=Path, action="append", default=[])
    ap.add_argument("--asm-root", type=Path)
    ap.add_argument("--m64", action="store_true", help="give assembly .bss pointers separate 8-byte slots")
    ap.add_argument("--rom-data", type=Path, help="the matching tree (conker/): load its ROM data (romdata.py), "
                    "found in the files that git does not ignore")
    ap.add_argument("--coff", action="store_true", help="COFF objects (the Windows build): llvm-nm, llvm-objdump, "
                    "and the assignments of stubs.ld also as .set lines in stubs.c")
    ap.add_argument("--window-base", type=lambda s: int(s, 0), default=0,
                    help="the base H of the 4 GB window (PORT_H of port/memory.h): added to the addresses of stubs.ld")
    ap.add_argument("objs", nargs="+", type=Path)
    args = ap.parse_args()
    if args.window_base % (1 << 32) or (args.window_base and args.coff):
        ap.error("--window-base must be a multiple of 4 GB, and the Windows build (--coff) has no window base")
    h = args.window_base
    if args.coff:
        TOOLS.update(nm="llvm-nm", objdump="llvm-objdump")
    defined, wanted = set(), set()
    for o in args.objs:
        defined |= nm(o, True)
        wanted |= nm(o, False)
    lib_wanted = set()
    for lib in args.lib:
        defined |= nm(lib, True)
        lib_wanted |= nm(lib, False)
    for lay in args.layout:
        defined |= layout_names(lay)
    need = sorted(n for n in wanted - defined if not RUNTIME.match(n) and not (args.coff and COFF_RUNTIME.match(n)))
    calls = called(args.objs)
    funcs = [n for n in need if n in calls]
    bss = asm_bss(args.asm_root) if args.asm_root else {}
    # The .bss of a hand-written file that only its C version reads (port/src/asm/scriptinterp.c reads
    # gScriptStack): the same N64 layout as the labels that game code reads.
    need = sorted(set(need) | {n for n in lib_wanted - defined if n in bss})
    zeroed = [n for n in need if n not in calls and n in bss]
    data = [n for n in need if n not in calls and n not in bss]
    loadable, notes, gamedata = romdata.classify(data, args.rom_data) if args.rom_data else ([], {}, (0, 0))
    fromrom = {x[0] for x in loadable}
    data = [n for n in data if n not in fromrom]
    args.outdir.mkdir(parents=True, exist_ok=True)
    c = ["/* Written by port/tools/genstubs.py. Do not edit. Each stub is a trap, not an implementation. */",
         "void port_trapStub(const char *name) __attribute__((noreturn));", ""]
    c += [f"void {n}(void) __attribute__((noreturn));\nvoid {n}(void) {{ port_trapStub(\"{n}\"); }}" for n in funcs]
    c += ["", "/* .bss of hand-written assembly: zeroed, as on the N64, one array for each run of labels that are next to"
          "   each other on the N64. stubs.ld places each label that game code needs at its offset. */"]
    placed = []
    wide = WIDE64.intersection(zeroed) if args.m64 else set()
    for run in bss_runs(bss):
        if not any(n in zeroed for n, _, _ in run):
            continue
        base, start = f"port_asmBss_{run[0][1]:08X}", run[0][1]
        size = run[-1][1] + run[-1][2] - start
        c += [f"unsigned char {base}[{size}] __attribute__((aligned(16)));"]
        placed += [f"{n} = {base} + 0x{a - start:X};" for n, a, _ in run if n in zeroed and n not in wide]
    for n in sorted(wide):
        c += [f"unsigned char port_asmBss_{n}[8] __attribute__((aligned(8)));"]
        placed += [f"{n} = port_asmBss_{n};"]
    c += ["", f"const unsigned port_dataStubCount = {len(data)};",
          "const char *const port_dataStubNames[] = {"] + [f'    "{n}",' for n in data] + ["    0,", "};", ""]
    ld = ["/* Written by port/tools/genstubs.py: the trap slots of the data stubs (port_dataStubNames). */"]
    ld += [f"{n} = 0x{h + PORT_TRAP_BASE + i * SLOT:08X};" for i, n in enumerate(data)]
    ld += ["/* The .bss labels of hand-written assembly, at their N64 offsets in the arrays of stubs.c. */"] + placed
    ld += ["/* The game data that the program loads from the ROM at its N64 address (port/src/data/romdata.c). */"]
    ld += [f"{x[0]} = 0x{h + x[2]:08X};" for x in loadable]
    if args.coff:
        c += ["/* --coff: the assignments of stubs.ld, as assembler symbols (PE has no linker scripts). */"]
        for line in ld:
            m = re.match(r"(\w+) = (.+);$", line)
            if m:
                c += [f'__asm__(".globl {m.group(1)}\\n.set {m.group(1)}, {m.group(2)}");']
        c += [""]
    (args.outdir / "stubs.c").write_text("\n".join(c))
    romdata.write(args.outdir, loadable, gamedata)
    (args.outdir / "stubs.ld").write_text("\n".join(ld) + "\n")
    (args.outdir / "stubs.txt").write_text("".join(f"function {n}\n" for n in funcs) +
                                           "".join(f"data {n}\n" for n in data))
    (args.outdir / "romdata.txt").write_text("".join(f"rom {x[0]} {'rom' if x[7] == 0 else 'game_data'}+0x{x[1]:X} 0x{x[2]:08X} 0x{x[3]:X} {x[9]}\n" for x in loadable) +
                                             "".join(f"stub {n}: {r}\n" for n, r in sorted(notes.items())))
    print(f"genstubs: {len(funcs)} function stubs, {len(data)} data stubs, {len(zeroed)} .bss labels of .s files, "
          f"{len(loadable)} objects loaded from the ROM")
    return 0


if __name__ == "__main__":
    sys.exit(main())
