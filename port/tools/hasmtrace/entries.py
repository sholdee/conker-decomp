#!/usr/bin/env python3
"""The hand-written routines of the US build, and what reaches them (port/docs/research/hasm-equiv.md).

    entries.py [--elf conker/build/conker.us.elf] [--out build/hasmtrace]

It reads the hasm segments of conker/conker.us.yaml and their .s files in conker/src, and the matching
build's ELF (disassembled with mips-linux-gnu-objdump, in the toolchain container if the host has none).
It needs no ROM. It writes, under --out:

  labels.tsv    every glabel of a hasm file's .text: name, address, file, and how it is entered
                (jal: some jal of the build targets it; jalr: its address is loaded by lui/addiu in code,
                so it can be called through a pointer; internal: only branches or a fall-through reach it)
  routines.tsv  every entry (jal or jalr label): its file, the instructions that it can reach (a walk of
                its branches and fall-throughs, not into its calls), its mnemonics, its calls, and the
                calls of jal in C code to it (caller function, count of sites)
  tables.tsv    each data table that hasm code loads and that holds hasm code addresses (jump tables, pointer
                tables): symbol, addresses
  sites.tsv     every jal and jalr of the build: address, mnemonic, operands, function
  funcs.tsv     every function symbol of the ELF: address, size, name (to name the callers of a run)

A routine is a set of instructions, not a span of lines: math_cos falls through into math_sin, so the
routine math_cos holds math_sin's instructions too. A jump table (jr of a register other than ra) is named in
the "notes" column; its targets are found from the jlabels of the file.
"""
import argparse
import re
import shutil
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
INSN = re.compile(r"^\s*/\*\s*([0-9A-F]+)\s+([0-9A-F]{8})\s+([0-9A-F]{8})\s*\*/\s+(\S+)\s*(.*)$")
LABEL = re.compile(r"^\s*(?:glabel|jlabel|alabel|dlabel)\s+(\S+)|^\s*(\.?L[0-9A-Fa-f_]+|\w+):\s*$")
BRANCH = {"b", "beq", "bne", "beqz", "bnez", "blez", "bgtz", "bltz", "bgez", "beql", "bnel", "beqzl", "bnezl",
          "blezl", "bgtzl", "bltzl", "bgezl", "bc1t", "bc1f", "bc1tl", "bc1fl", "bal", "bltzal", "bgezal"}
STOP = {"b", "j", "jr", "eret"}  # no fall-through after the delay slot (jr: a return or a jump table)


def hasm_files():
    text = (REPO / "conker" / "conker.us.yaml").read_text()
    return [m.group(1).strip() for m in re.finditer(r"\[\s*0x[0-9A-Fa-f]+\s*,\s*hasm\s*,\s*([^\],]+)", text)]


def parse(files):
    insns = {}  # vram -> (file, mnemonic, operands, word)
    order = []  # vrams in file order
    labels = {}  # name -> vram (or None for a label at the end of a file)
    glabels = []  # (name, vram, file)
    jlabels = defaultdict(list)  # file -> jump-table labels
    counts = {}
    for f in files:
        path = REPO / "conker" / "src" / (f + ".s")
        section = ".text"
        pending = []
        n = 0
        for line in path.read_text().splitlines():
            s = line.split("#")[0].rstrip()
            ms = re.match(r"^\s*\.section\s+([.\w]+)", s)
            if ms:
                section = ms.group(1)
                continue
            if section != ".text":
                continue
            m = INSN.match(line)
            if m:
                vram = int(m.group(2), 16)
                insns[vram] = (f, m.group(4), re.sub(r"/\*.*?\*/", "", m.group(5)).strip(), m.group(3))
                order.append(vram)
                for kind, name in pending:
                    labels[name] = vram
                    if kind == "glabel":
                        glabels.append((name, vram, f))
                    if kind == "jlabel":
                        jlabels[f].append(vram)
                pending = []
                n += 1
                continue
            ml = LABEL.match(s)
            if ml:
                kind = s.split()[0] if ml.group(1) else "local"
                pending.append((kind, ml.group(1) or ml.group(2)))
        counts[f] = n
    return insns, order, labels, glabels, jlabels, counts


def target(ops, labels):
    name = ops.split(",")[-1].strip()
    return labels.get(name), name


SYMREF = re.compile(r"%(?:hi|lo)\(\s*([A-Za-z_.$][\w.$]*)\s*"
                    r"(?:([+-])\s*(0[xX][0-9a-fA-F]+|[0-9]+)\s*)?\)")


def walk(entry, insns, order, labels, jlabels, tables=None):
    """The instructions reachable from entry without entering calls; the calls; notes.

    A computed jump (jr of a register other than ra, or jalr) can go to: the jlabels of the file, the code
    labels or label offsets that the routine loads (%hi/%lo), and the code addresses in a data table that the routine
    loads (tables: symbol -> addresses, from the ELF; the jtbl_ jump tables and pointer tables such as
    gScriptBuiltins). These are added until nothing new is found. A jr through a register with none of these
    is a return in the routine's own convention."""
    tables = tables or {}
    index = {v: i for i, v in enumerate(order)}
    seen, calls, notes = set(), set(), set()
    todo = [entry]
    computed = False
    done_refs = set()
    while True:
        while todo:
            v = todo.pop()
            while v in insns and v not in seen:
                seen.add(v)
                f, mn, ops, _ = insns[v]
                nxt = order[index[v] + 1] if index[v] + 1 < len(order) else None
                if mn in BRANCH or mn == "j":
                    t, name = target(ops, labels)
                    if t is None:
                        notes.add("branch to %s outside hasm" % name)
                    elif mn in ("bal", "bltzal", "bgezal"):
                        calls.add(name)
                    else:
                        todo.append(t)
                elif mn == "jal":
                    calls.add(target(ops, labels)[1])
                elif mn == "jalr":
                    notes.add("jalr")
                    computed = True
                elif mn == "jr" and ops.strip() != "$ra":
                    notes.add("jr %s" % ops.strip())
                    computed = True
                    todo.extend(jlabels[f])
                if mn in STOP:
                    if nxt is not None:  # the delay slot
                        seen.add(nxt)
                    break
                v = nxt
        if not computed:
            break
        new = []
        for v in seen:
            for sym, sign, amount in SYMREF.findall(insns[v][2]):
                offset = int(amount or "0", 16 if amount.startswith(("0x", "0X")) else 10)
                if sign == "-":
                    offset = -offset
                # boot_romEntry jumps through the KSEG0 alias before the TLB is set up.
                if sym == "boot_mapCodeSegment" and offset == 0x70000000:
                    offset = 0
                ref = (sym, offset)
                if ref in done_refs:
                    continue
                done_refs.add(ref)
                if sym in tables:
                    notes.add("table " + sym)
                    new.extend(tables[sym])
                else:
                    base = labels.get(sym)
                    if base is not None and base + offset in insns:
                        suffix = f"{offset:+#x}" if offset else ""
                        notes.add("label " + sym + suffix)
                        new.append(base + offset)
        new = [t for t in new if t not in seen]
        if not new:
            break
        todo = new
    return seen, calls, notes


def elf_reader(path):
    """word(vaddr) -> the 32-bit big-endian word of the ELF's loaded sections at vaddr, or None."""
    import struct
    data = Path(path).read_bytes()
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum = struct.unpack_from(">HH", data, 0x2E)
    secs = []
    for i in range(shnum):
        _, typ, _, addr, off, size = struct.unpack_from(">IIIIII", data, shoff + i * shentsize)
        if addr and typ != 8:  # not SHT_NOBITS
            secs.append((addr, off, size))

    def word(v):
        for addr, off, size in secs:
            if addr <= v and v + 4 <= addr + size:
                return struct.unpack_from(">I", data, off + v - addr)[0]
        return None
    return word


def find_tables(insns, symaddr, elf, code):
    """For each data symbol that hasm code loads: the hasm code addresses among the code addresses that its words
    hold, in a row (a table can mix hand-written handlers and C functions: gScriptBuiltins)."""
    word = elf_reader(elf)
    tables = {}
    for v, (_, _, ops, _) in insns.items():
        for sym, _, _ in SYMREF.findall(ops):
            if sym in tables or sym not in symaddr or symaddr[sym] in insns:
                continue
            out, a = [], symaddr[sym]
            while len(out) < 512:
                w = word(a)
                if w == 0 and word(a + 4) in code:  # an empty slot (gScriptOpHandlers[0])
                    a += 4
                    continue
                if w is None or w not in code:
                    break
                out.append(w)
                a += 4
            tables[sym] = [w for w in out if w in insns]
    return {k: v for k, v in tables.items() if v}


def objdump(elf):
    tool = "mips-linux-gnu-objdump"
    if shutil.which(tool):
        run = [tool]
    else:
        run = ["podman", "exec", "conker-tc", tool]
    dis = subprocess.run(run + ["-d", "--no-show-raw-insn", str(elf)], capture_output=True, text=True, check=True).stdout
    syms = subprocess.run(run[:-1] + ["mips-linux-gnu-nm", "-n", "-S", str(elf)], capture_output=True, text=True,
                          check=True).stdout
    return dis, syms


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--elf", default=str(REPO / "conker" / "build" / "conker.us.elf"))
    ap.add_argument("--out", default=str(REPO / "build" / "hasmtrace"))
    a = ap.parse_args()
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)

    files = hasm_files()
    insns, order, labels, glabels, jlabels, counts = parse(files)
    dis, syms = objdump(Path(a.elf).resolve())

    funcs = []
    for line in syms.splitlines():
        p = line.split()
        if len(p) == 4 and p[2] in "tTW":
            funcs.append((int(p[0], 16), int(p[1], 16), p[3]))
    with open(out / "funcs.tsv", "w") as fo:
        for addr, size, name in funcs:
            fo.write("%08X\t%d\t%s\n" % (addr, size, name))
    hasm_vrams = set(insns)
    symaddr = {}
    for line in syms.splitlines():
        p = line.split()
        if len(p) >= 3:
            symaddr.setdefault(p[-1], int(p[0], 16))
    tables = find_tables(insns, symaddr, Path(a.elf).resolve(), set(insns) | {f[0] for f in funcs})
    with open(out / "tables.tsv", "w") as fo:
        for sym, ts in sorted(tables.items()):
            fo.write("%s\t%s\n" % (sym, " ".join("%08X" % t for t in ts)))

    # the jal sites of the whole build, and the addresses that code loads with lui + addiu (pointers)
    jal_sites = defaultdict(list)  # target -> [(site, function)]
    loaded = set()
    sites = []  # every jal and jalr: (address, mnemonic, operands, function)
    func = None
    his = {}
    for line in dis.splitlines():
        m = re.match(r"^([0-9a-f]{8}) <(.+)>:$", line)
        if m:
            func, his = m.group(2), {}
            continue
        m = re.match(r"^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$", line)
        if not m:
            continue
        site, mn, ops = int(m.group(1), 16), m.group(2), m.group(3)
        if mn in ("jal", "jalr"):
            sites.append((site, mn, ops, func))
        if mn == "jal":
            t = re.match(r"([0-9a-f]+)", ops)
            if t:
                jal_sites[int(t.group(1), 16)].append((site, func))
        elif mn == "lui":
            r, imm = [x.strip() for x in ops.split(",")[:2]]
            his[r] = int(imm, 0) << 16
        elif mn == "addiu":
            p = [x.strip() for x in ops.split(",")]
            if len(p) == 3 and p[1] in his:
                v = (his[p[1]] + int(p[2], 0)) & 0xFFFFFFFF
                if v in hasm_vrams:
                    loaded.add(v)

    with open(out / "sites.tsv", "w") as fo:
        for site, mn, ops, fn in sites:
            fo.write("%08X\t%s\t%s\t%s\n" % (site, mn, ops, fn))

    with open(out / "labels.tsv", "w") as fo:
        fo.write("name\taddress\tfile\tentered\n")
        entries = []
        for name, vram, f in glabels:
            kind = "jal" if vram in jal_sites else "jalr" if vram in loaded else "internal"
            fo.write("%s\t%08X\t%s\t%s\n" % (name, vram, f, kind))
            if kind != "internal":
                entries.append((name, vram, f, kind))
        # a file whose first instruction no jal or pointer reaches still gets its first glabel as an entry
        # (hardware entry points: the boot entry, the exception vector code)
        have = {f for _, _, f, _ in entries}
        for name, vram, f in glabels:
            if f not in have:
                entries.append((name, vram, f, "first"))
                have.add(f)

    with open(out / "routines.tsv", "w") as fo:
        fo.write("name\taddress\tfile\tentered\tfile_instructions\tinstructions\tmnemonics\tcalls\t"
                 "c_callers\tnotes\n")
        for name, vram, f, kind in sorted(entries, key=lambda e: e[1]):
            seen, calls, notes = walk(vram, insns, order, labels, jlabels, tables)
            mns = sorted({insns[v][1] for v in seen})
            callers = defaultdict(int)
            for site, fn in jal_sites.get(vram, ()):
                if site not in hasm_vrams:
                    callers[fn] += 1
            fo.write("%s\t%08X\t%s\t%s\t%d\t%d\t%s\t%s\t%s\t%s\n" % (
                name, vram, f, kind, counts[f], len(seen), " ".join(mns), " ".join(sorted(calls)),
                " ".join("%s:%d" % kv for kv in sorted(callers.items())), "; ".join(sorted(notes))))
    # the C functions that call a routine with jal: a second run (hasmtrace.sh --set c) tells which of them ran,
    # so that a routine that such a function can call is on the path even if this run did not call it
    callers = {}
    for vram in {e[1] for e in entries}:
        for site, fn in jal_sites.get(vram, ()):
            if site not in hasm_vrams:
                callers[fn] = None
    addr = {n: a for a, _, n in funcs}
    with open(out / "ccallers.tsv", "w") as fo:
        fo.write("name\taddress\n")
        for fn in sorted(callers, key=lambda n: addr[n]):
            fo.write("%s\t%08X\n" % (fn, addr[fn]))
    print("%d C callers" % len(callers), file=sys.stderr)
    print("%d hasm files, %d instructions, %d glabels, %d entries" % (
        len(files), sum(counts.values()), len(glabels), len(entries)), file=sys.stderr)


if __name__ == "__main__":
    main()
