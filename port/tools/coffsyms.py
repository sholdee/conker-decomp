#!/usr/bin/env python3
"""The symbol assignments of the port's linker scripts, for the Windows build (phase 7). PE has no linker scripts.

    coffsyms.py write OUT.c LAYOUT.ld... [--from EXE]
    coffsyms.py check EXE LAYOUT.ld...
    coffsyms.py run SECTIONS.ld... -- COMPILE-COMMAND...

`write` turns each assignment `NAME = 0xVALUE;` of the files into an absolute assembler symbol in OUT.c (a C file of
top-level `__asm__` lines, so that the build needs no assembler language). An assignment relative to another
symbol (`NAME = SYMBOL;` or `NAME = SYMBOL + 0xOFFSET;`, as in src/data/layout.ld and src/data/bloodlayout.ld) cannot be an
assembler symbol of another object in COFF. So the build links the program twice: the first link takes 0 for each
relative assignment, and `write --from EXE` reads the first program's symbols (llvm-nm) and gives each relative
assignment its absolute value. The symbols take no space, so the second link has the same layout.

`check` reads the final program's symbols and stops if a relative assignment does not equal its SYMBOL plus offset
(the two links did not lay out the program the same way), or if a layout rule of the linker scripts fails. The rules
are the ASSERTs of src/data/bloodlayout.ld and src/data/savelayout.ld, which PE has no form for, and the order of the bank
loader's five variables (src/data/banklayout.ld).

`run` is the compiler launcher of the game's objects in the Windows build. It runs the compile command, then gives
each input section that an output section of the SECTIONS.ld scripts places (`KEEP(*(port_bank0))` and the others)
a COFF grouped name: `.bss$`, `.rdata$` or `.data$`, then the script's name and the section's place in the scripts.
The PE linker puts the grouped sections of one base name together, in the order of their names, so the sections
keep the order of the scripts with no gap but their alignment. The port's layout headers keep their section names
(port/tools/porteditcheck.py), so both builds read one set of headers and linker scripts.
"""
import re
import subprocess
import sys
from pathlib import Path

ABSOLUTE = re.compile(r"^\s*([A-Za-z_]\w*)\s*=\s*(0x[0-9A-Fa-f]+|\d+)\s*;", re.M)
RELATIVE = re.compile(r"^\s*([A-Za-z_]\w*)\s*=\s*([A-Za-z_]\w*)\s*(?:([+-])\s*(0x[0-9A-Fa-f]+|\d+))?\s*;", re.M)


def assignments(paths):
    absolute, relative = [], []
    for path in paths:
        text = re.sub(r"/\*.*?\*/", "", Path(path).read_text(), flags=re.S)
        absolute += [(m.group(1), int(m.group(2), 0)) for m in ABSOLUTE.finditer(text)]
        for m in RELATIVE.finditer(text):
            offset = int(m.group(4), 0) if m.group(4) else 0
            relative.append((m.group(1), m.group(2), -offset if m.group(3) == "-" else offset))
    return absolute, relative


def symbols(exe):
    out = subprocess.run(["llvm-nm", str(exe)], capture_output=True, text=True, check=True).stdout
    table = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            table.setdefault(parts[2], []).append(int(parts[0], 16))
    return table


def one(table, name):
    values = table.get(name, [])
    if len(values) != 1:
        sys.exit(f"coffsyms: {name}: {len(values)} definitions in the program (need 1)")
    return values[0]


def image_end(exe):
    """The end of a PE32+ program in memory: its image base plus its size of image. It is the Windows `_end`, which
    ELF linkers define after the program's last section (port/src/picture/picture_effect_assets.c reads it)."""
    data = Path(exe).read_bytes()
    pe = int.from_bytes(data[0x3C:0x40], "little")
    opt = pe + 4 + 20
    if data[pe:pe + 4] != b"PE\x00\x00" or data[opt:opt + 2] != b"\x0b\x02":
        sys.exit(f"coffsyms: {exe}: not a PE32+ program")
    return int.from_bytes(data[opt + 24:opt + 32], "little") + int.from_bytes(data[opt + 56:opt + 60], "little")


def write(out, paths, exe):
    absolute, relative = assignments(paths)
    table = symbols(exe) if exe else {}
    lines = ["/* Written by port/tools/coffsyms.py from " + ", ".join(Path(p).name for p in paths) + ". */"]
    for name, value in absolute:
        lines.append(f'__asm__(".globl {name}\\n.set {name}, 0x{value:X}");')
    for name, base, offset in relative:
        value = (one(table, base) + offset) & 0xFFFFFFFFFFFFFFFF if exe else 0
        lines.append(f'__asm__(".globl {name}\\n.set {name}, 0x{value:X}"); /* {base} {offset:+#x} */')
    lines.append(f'__asm__(".globl _end\\n.set _end, 0x{image_end(exe) if exe else 0:X}"); /* the image end */')
    Path(out).write_text("\n".join(lines) + "\n")
    return 0


# The layout rules of the linker scripts: (description, left symbol, right symbol, offset), left == right + offset.
RULES = [
    ("src/data/savelayout.ld: the EEPROM buffer follows the mode settings record", "gEepromBuffer",
     "gModeSettingsRecord", 0x68),
    ("src/data/bloodlayout.ld: port_gBloodProfileBlock is the start of the block", "port_gBloodProfileBlock",
     "gBloodProfiles", 0),
    ("src/data/bloodlayout.ld: the block is 20 entries of 0x10 bytes (the last table, 2 entries, ends it)", "D_800A40F8",
     "gBloodProfiles", 0x140 - 0x20),
]
BLOOD = ["gBloodProfiles", "gTedizBloodProfiles", "gUgaBugaBloodProfiles", "gVillagerHatBloodProfiles",
         "gVillagerBonnetBloodProfiles", "gZombieDressBloodProfiles", "gZombieSuitBloodProfiles",
         "gBroadTedizBloodProfiles", "D_800A40F8"]
BANKS = ["gBankListsReady", "gLoadedBanks", "gFreeBanks", "gDmaBanks", "gReleaseBanks"]
# The 64-bit layout of the bank loader's block, as the Linux link gives it (src/data/banklayout.ld): the byte, then four
# 8-byte pointers from 8 on.
RULES += [(f"src/data/banklayout.ld: {name} is at 0x{8 * i:X} in the block", name, "gBankListsReady", 8 * i)
          for i, name in enumerate(BANKS) if i > 0]


def check(exe, paths):
    _, relative = assignments(paths)
    table = symbols(exe)
    bad = []
    for name, base, offset in relative:
        want = (one(table, base) + offset) & 0xFFFFFFFFFFFFFFFF
        if one(table, name) != want:
            bad.append(f"{name} is 0x{one(table, name):X}, and {base}{offset:+#x} is 0x{want:X}")
    if one(table, "_end") != image_end(exe):
        bad.append(f"_end is 0x{one(table, '_end'):X}, and the image ends at 0x{image_end(exe):X}")
    for what, left, right, offset in RULES:
        if one(table, left) != one(table, right) + offset:
            bad.append(f"{what}: {left} 0x{one(table, left):X}, {right} 0x{one(table, right):X}")
    for order in (BLOOD, BANKS):
        at = [one(table, n) for n in order]
        if at != sorted(at):
            bad.append("out of order: " + ", ".join(f"{n} 0x{a:X}" for n, a in zip(order, at)))
    if bad:
        print("coffsyms: " + "\ncoffsyms: ".join(bad), file=sys.stderr)
        return 1
    print(f"coffsyms: {len(relative)} relative assignments and {len(RULES) + 2} layout rules hold")
    return 0


def placed(scripts):
    """[(input section name, anchor of the INSERT, new name suffix)] in the order of the scripts."""
    out = []
    for path in scripts:
        text = re.sub(r"/\*.*?\*/", " ", Path(path).read_text(), flags=re.S)
        anchor = re.search(r"INSERT\s+(?:AFTER|BEFORE)\s+(\S+?)\s*;", text)
        anchor = anchor.group(1) if anchor else ".data"
        names = re.findall(r"KEEP\s*\(\s*\*\s*\(\s*([A-Za-z_]\w*)\s*\)\s*\)", text)
        out += [(n, anchor, f"port_{Path(path).stem}{i:02d}") for i, n in enumerate(names)]
    return out


def run(scripts, cmd):
    rc = subprocess.run(cmd).returncode
    if rc != 0 or "-o" not in cmd:
        return rc
    obj = cmd[cmd.index("-o") + 1]
    heads = subprocess.run(["llvm-objdump", "-h", obj], capture_output=True, text=True, check=True).stdout
    kinds = {}
    for line in heads.splitlines():
        parts = line.split()
        if len(parts) >= 5 and parts[0].isdigit():
            kinds[parts[1]] = parts[-1] if parts[-1] in ("TEXT", "DATA", "BSS") else "DATA"
    renames, first = [], set()
    for name, anchor, suffix in placed(scripts):
        if name in kinds:
            base = ".bss" if kinds[name] == "BSS" else ".rdata" if anchor == ".rodata" else ".data"
            renames.append((name, f"{base}${suffix}"))
            if suffix.endswith("00"):
                first.add(name)
    if renames:
        rename_sections(obj, dict(renames), first)
    return 0


def rename_sections(obj, renames, first=()):
    """Renames sections of a COFF object in place (llvm-objcopy 18 cannot rename COFF sections). A long name is
    `/OFFSET` into the string table; each new name is added at the end of the string table, which ends the file.
    An ELF output section is aligned to the largest alignment of its input sections, and its first input starts at
    its start. So each section of `first` (the first of a script) takes the largest alignment of the renamed
    sections: the bank loader's byte then starts on 8 bytes, and the pointers after it are at 8 to 0x20, as on
    Linux."""
    data = bytearray(Path(obj).read_bytes())
    if data[0:4] == b"\x00\x00\xff\xff":
        sys.exit(f"coffsyms: {obj}: a big COFF object, which this does not read")
    sections = int.from_bytes(data[2:4], "little")
    symtab = int.from_bytes(data[8:12], "little")
    symbols = int.from_bytes(data[12:16], "little")
    optional = int.from_bytes(data[16:18], "little")
    strtab = symtab + symbols * 18
    if strtab + 4 > len(data) or strtab + int.from_bytes(data[strtab:strtab + 4], "little") != len(data):
        sys.exit(f"coffsyms: {obj}: the string table does not end the file")
    headers = []
    for i in range(sections):
        at = 20 + optional + 40 * i
        raw = bytes(data[at:at + 8]).rstrip(b"\x00")
        if raw.startswith(b"/"):
            start = strtab + int(raw[1:])
            name = bytes(data[start:data.index(b"\x00", start)]).decode()
        else:
            name = raw.decode()
        headers.append((at, name))
        if name in renames:
            offset = len(data) - strtab
            data += renames[name].encode() + b"\x00"
            field = f"/{offset}".encode()
            if len(field) > 8:
                sys.exit(f"coffsyms: {obj}: the string table is too large for a section name")
            data[at:at + 8] = field.ljust(8, b"\x00")
    align = lambda at: (int.from_bytes(data[at + 36:at + 40], "little") >> 20) & 0xF  # IMAGE_SCN_ALIGN_*: log2 + 1
    most = max((align(at) for at, name in headers if name in renames), default=0)
    for at, name in headers:
        if name in first and align(at) < most:
            flags = int.from_bytes(data[at + 36:at + 40], "little") & ~(0xF << 20) | most << 20
            data[at + 36:at + 40] = flags.to_bytes(4, "little")
    data[strtab:strtab + 4] = (len(data) - strtab).to_bytes(4, "little")
    Path(obj).write_bytes(data)


def main(argv):
    if len(argv) >= 3 and argv[0] == "run" and "--" in argv:
        i = argv.index("--")
        return run(argv[1:i], argv[i + 1:])
    if len(argv) >= 3 and argv[0] == "write":
        exe = None
        if "--from" in argv:
            i = argv.index("--from")
            exe, argv = argv[i + 1], argv[:i] + argv[i + 2:]
        return write(argv[1], argv[2:], exe)
    if len(argv) >= 3 and argv[0] == "check":
        return check(argv[1], argv[2:])
    sys.exit(__doc__.split("\n\n")[1])


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
