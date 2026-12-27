#!/usr/bin/env python3
"""The routines on the attract path, their instructions and their state (port/docs/research/hasm-equiv.md).

    analyze.py [DIR]      (default build/hasmtrace: the outputs of hasmtrace.sh and hasmtrace.sh --set c)

It writes DIR/path.tsv: one row per routine on the path. A routine is on the path if the run called it
("ran"), or if it is not in the run but a jal reaches it from a C function that ran in the C run (DIR/c) or
from a routine on the path ("static"). Per row: the file, the instructions that the routine reaches, the
calls, the first frame, the callers, the registers that it can read before it writes them (its inputs), the
registers that it writes, the globals it loads and stores (by %lo symbol), the base registers of its other
memory accesses, and its instructions by their encoding (the word, decoded; not the assembler's pseudo-ops:
nop is sll, beqz is beq, move is addu or or). It also writes DIR/isa.tsv: each decoded instruction of the
path, with the number of routines and of static instructions that use it, and whether MIPSFP, the list of an
early test model that is no longer in the tree, has it.

It prints every total (routines, distinct instructions and the whole-file bound beside each, by
class and by C status; the instruction set; the computed jumps that are returns), writes them to
DIR/totals.json, and writes DIR/path.md, the table of the routines that need a C equivalent.
"""
import sys
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import entries as E  # noqa: E402

SPECIAL = {0: "sll", 2: "srl", 3: "sra", 4: "sllv", 6: "srlv", 7: "srav", 8: "jr", 9: "jalr", 12: "syscall",
           13: "break", 15: "sync", 16: "mfhi", 17: "mthi", 18: "mflo", 19: "mtlo", 20: "dsllv", 22: "dsrlv",
           23: "dsrav", 24: "mult", 25: "multu", 26: "div", 27: "divu", 28: "dmult", 29: "dmultu", 30: "ddiv",
           31: "ddivu", 32: "add", 33: "addu", 34: "sub", 35: "subu", 36: "and", 37: "or", 38: "xor", 39: "nor",
           42: "slt", 43: "sltu", 44: "dadd", 45: "daddu", 46: "dsub", 47: "dsubu", 52: "teq", 56: "dsll",
           58: "dsrl", 59: "dsra", 60: "dsll32", 62: "dsrl32", 63: "dsra32"}
REGIMM = {0: "bltz", 1: "bgez", 2: "bltzl", 3: "bgezl", 16: "bltzal", 17: "bgezal"}
PRIMARY = {2: "j", 3: "jal", 4: "beq", 5: "bne", 6: "blez", 7: "bgtz", 8: "addi", 9: "addiu", 10: "slti",
           11: "sltiu", 12: "andi", 13: "ori", 14: "xori", 15: "lui", 20: "beql", 21: "bnel", 22: "blezl",
           23: "bgtzl", 24: "daddi", 25: "daddiu", 26: "ldl", 27: "ldr", 32: "lb", 33: "lh", 34: "lwl", 35: "lw",
           36: "lbu", 37: "lhu", 38: "lwr", 39: "lwu", 40: "sb", 41: "sh", 42: "swl", 43: "sw", 44: "sdl",
           45: "sdr", 46: "swr", 47: "cache", 49: "lwc1", 53: "ldc1", 55: "ld", 57: "swc1", 61: "sdc1", 63: "sd"}
COP1_FN = {0: "add", 1: "sub", 2: "mul", 3: "div", 4: "sqrt", 5: "abs", 6: "mov", 7: "neg", 8: "round.l",
           9: "trunc.l", 10: "ceil.l", 11: "floor.l", 12: "round.w", 13: "trunc.w", 14: "ceil.w", 15: "floor.w",
           32: "cvt.s", 33: "cvt.d", 36: "cvt.w", 37: "cvt.l"}
CONDS = "f un eq ueq olt ult ole ule sf ngle seq ngl lt nge le ngt".split()
FMT = {16: "s", 17: "d", 20: "w", 21: "l"}
# what port/tests/mipsfp.py executes, in decoded names (its nop is sll, its beqz/bnez are beq/bne)
MIPSFP = {"sll", "or", "and", "addu", "subu", "ori", "andi", "addiu", "lui", "mtc1", "mfc1", "lwc1", "swc1", "lw",
          "sw", "mov.s", "neg.s", "abs.s", "add.s", "sub.s", "mul.s", "div.s", "c.eq.s", "c.olt.s", "c.ult.s",
          "c.ule.s", "c.ole.s", "c.un.s", "bc1t", "bc1f", "bc1tl", "bc1fl", "beq", "bne", "j", "jal", "jr"}


def decode(word):
    op = word >> 26
    if op == 0:
        return SPECIAL.get(word & 63, "special.%d" % (word & 63))
    if op == 1:
        return REGIMM.get((word >> 16) & 31, "regimm")
    if op == 16:
        rs = (word >> 21) & 31
        return {0: "mfc0", 4: "mtc0", 16: {1: "tlbr", 2: "tlbwi", 6: "tlbwr", 8: "tlbp", 24: "eret"}.get(
            word & 63, "cop0")}.get(rs, "cop0")
    if op == 17:
        rs = (word >> 21) & 31
        if rs in (0, 1, 2, 4, 5, 6):
            return {0: "mfc1", 1: "dmfc1", 2: "cfc1", 4: "mtc1", 5: "dmtc1", 6: "ctc1"}[rs]
        if rs == 8:
            return ["bc1f", "bc1t", "bc1fl", "bc1tl"][(word >> 16) & 3]
        fn, fmt = word & 63, FMT.get(rs, "?")
        if fn >= 48:
            return "c.%s.%s" % (CONDS[fn & 15], fmt)
        return "%s.%s" % (COP1_FN.get(fn, "cop1.%d" % fn), fmt)
    return PRIMARY.get(op, "op%d" % op)


STORES = {"sb", "sh", "sw", "swl", "swr", "sd", "sdl", "sdr", "swc1", "sdc1"}
NODEST = STORES | {"beq", "bne", "beql", "bnel", "beqz", "bnez", "beqzl", "bnezl", "blez", "bgtz", "bltz", "bgez",
                   "blezl", "bgtzl", "bltzl", "bgezl", "jr", "mult", "multu", "div", "divu", "dmult", "dmultu",
                   "ddiv", "ddivu", "mthi", "mtlo", "mtc1", "mtc0", "ctc1", "dmtc1", "teq", "cache", "b", "j"}


def regs_of(mn, ops):
    """(read, written) register names of one instruction of the .s text."""
    parts = [p.strip() for p in E.re.split(r",(?![^(]*\))", ops) if p.strip()] if ops else []
    read, written = set(), set()
    for k, p in enumerate(parts):
        m = E.re.search(r"\((\$\w+)\)", p)
        if m:
            read.add(m.group(1))
        names = E.re.findall(r"\$\w+", E.re.sub(r"\(.*\)", "", p))
        for n in names:
            if k == 0 and mn not in NODEST:
                written.add(n)
            else:
                read.add(n)
    if mn in ("mtc1", "dmtc1", "ctc1", "mtc0") and len(parts) == 2:
        read.discard(parts[1]); written.add(parts[1])
    if mn.startswith("c.") or mn in ("mult", "multu", "div", "divu", "dmult", "dmultu", "ddiv", "ddivu"):
        written.add("$fcc" if mn.startswith("c.") else "$hilo")
    if mn.startswith("bc1"):
        read.add("$fcc")
    if mn in ("mfhi", "mflo"):
        read.add("$hilo")
    if mn in ("jal", "jalr", "bal", "bgezal", "bltzal"):
        written.add("$ra")
    read.discard("$zero"); written.discard("$zero")
    return read, written


CLOBBER = {"$v0", "$v1", "$f0", "$f2", "$at", "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8",
           "$t9", "$a0", "$a1", "$a2", "$a3", "$ra", "$hilo", "$fcc"} | {"$f%d" % i for i in range(20)}


def state(entry, insns, order, labels, jlabels, tables):
    """Inputs (maybe read before written), written registers, globals, memory bases."""
    seen, _, _ = E.walk(entry, insns, order, labels, jlabels, tables)
    index = {v: i for i, v in enumerate(order)}
    targets = ({t for ts in tables.values() for t in ts} | {t for ts in jlabels.values() for t in ts}
               | set(labels.values())) & seen

    def succ(v):
        f, mn, ops, _ = insns[v]
        nxt = order[index[v] + 1] if index[v] + 1 < len(order) else None
        prev = insns.get(order[index[v] - 1]) if index[v] else None
        if prev and prev[1] == "jalr":  # a call through a table: its handler is part of the routine
            return [s for s in [nxt] + sorted(targets) if s in seen]
        if prev and (prev[1] in E.BRANCH or prev[1] in ("j", "jr")) and prev[1] not in ("bal", "bltzal", "bgezal"):
            out = []
            t = E.target(prev[2], labels)[0] if prev[1] != "jr" else None
            if t is not None:
                out.append(t)
            if prev[1] == "jr" and prev[2].strip() != "$ra":
                out.extend(targets)  # a computed jump: any table target or loaded label that the walk found
            if prev[1] not in E.STOP and nxt is not None:
                out.append(nxt)
            return [s for s in out if s in seen]
        return [nxt] if nxt in seen else []

    info = {v: regs_of(insns[v][1], insns[v][2]) for v in seen}
    universe = set(CLOBBER)
    for r, w in info.values():
        universe |= r | w
    # a forward "maybe not yet written" analysis: a join keeps the union, so a register is an input if some
    # path from the entry reads it before any write
    undefined_in = {entry: set(universe)}
    inputs, written, glob_r, glob_w, bases = set(), set(), set(), set(), set()
    todo = [entry]
    while todo:
        v = todo.pop()
        u = undefined_in[v]
        r, w = info[v]
        mn, ops = insns[v][1], insns[v][2]
        inputs |= r & u
        written |= w
        if mn == "jal":  # the callee's results and the registers that it may change count as written
            w = w | CLOBBER
        out = u - w
        for s in succ(v):
            if s not in undefined_in or not out <= undefined_in[s]:
                undefined_in[s] = undefined_in.get(s, set()) | out
                todo.append(s)
    for v in seen:
        mn, ops = insns[v][1], insns[v][2]
        if not (mn in STORES or (mn[0] == "l" and mn != "lui")):
            continue
        m = E.re.search(r"%lo\(([^)]+)\)", ops)
        if m:
            (glob_w if mn in STORES else glob_r).add(m.group(1).split("+")[0].strip())
        else:
            b = E.re.search(r"\((\$\w+)\)", ops)
            if b:
                bases.add(b.group(1))
    return seen, sorted(inputs - {"$sp"}), sorted(written), sorted(glob_r), sorted(glob_w), sorted(bases)


HARDWARE = ("init/Boot/Exception", "init/Boot/Paging", "init/Boot/FaultDebugger", "init/Boot/EntryPoint",
            "libultra/os", "init/Boot/DebugTrap", "game/Debug/FatalTrap")  # traps: the host aborts
TRIBOX = {"math_triBoxOverlap", "math_triBoxFacePlane", "math_triBoxBevel2D", "math_triBoxBevel3D",
          "math_triBoxCheckPoint", "math_triBoxCheckLine", "math_triBoxSign3", "math_triBoxPointInTri",
          "math_storeTriPlane"}  # port/tests/tribox_check.py runs them in the MIPS model
INFLATE = "init/Boot/Inflate/"  # port/src/data/inflate.c is one decoder; test_equivalents.c tests it as a whole


def c_status(name, file, defs, tested):
    """How port/src covers a routine: T (checked against the .s in a model), V (checked against values worked
    out by hand), C (a C version and no test), builtin, no-op, or - (no C)."""
    if name in TRIBOX:
        return "T"
    if name == "boot_initInflateFixedTables":
        return "no-op"  # inflate.c keeps its own fixed tables; the C function does nothing
    if file.startswith(INFLATE):
        return "V"
    if name == "sqrtf":
        return "builtin"  # the host's sqrtf (ADR 0010); no test
    if name in defs:
        return "V" if name in tested else "C"
    return "-"


def load(d, name):
    rows = (d / name).read_text().splitlines()
    head = rows[0].split("\t")
    return [dict(zip(head, l.split("\t"))) for l in rows[1:]]


def main():
    d = Path(sys.argv[1] if len(sys.argv) > 1 else E.REPO / "build" / "hasmtrace")
    files = E.hasm_files()
    insns, order, labels, glabels, jlabels, counts = E.parse(files)
    tables = {}
    for l in (d / "tables.tsv").read_text().splitlines():
        sym, ts = l.split("\t")
        tables[sym] = [int(t, 16) for t in ts.split()]
    routines = {r["name"]: r for r in load(d, "routines.tsv")}
    ran = {r["name"]: r for r in load(d, "attract.tsv")}
    cran = set()
    if (d / "c" / "hits.tsv").exists():
        cran = {r["name"] for r in load(d / "c", "hits.tsv")}
    src = E.REPO / "port" / "src"
    defs = set()
    for f in (p for p in src.glob("*/*.c") if p.parent.name != "asm"):
        defs |= set(E.re.findall(r"^[A-Za-z_][\w \t*]*?\b(\w+)\(", f.read_text(), flags=E.re.M))
    tested = set(E.re.findall(r"\b(\w+)\(", (E.REPO / "port" / "tests" / "test_equivalents.c").read_text()))

    # the path: what ran, then the static additions (jal in a C function that ran; calls between routines)
    path = dict.fromkeys(ran)
    why = {n: "ran" for n in ran}
    for n, r in routines.items():
        if n not in path and r["c_callers"]:
            hit = sorted(f for f in (c.split(":")[0] for c in r["c_callers"].split()) if f in cran)
            if hit:
                path[n] = None
                why[n] = "static (C): jal in " + " ".join(hit[:3]) + (" ..." if len(hit) > 3 else "")
    changed = True
    while changed:
        changed = False
        for n in list(path):
            for c in (routines.get(n, {}).get("calls") or "").split():
                if c in routines and c not in path:
                    path[c] = None
                    why[c] = "static (calls): called by " + n
                    changed = True

    def is_part(n):  # ran, but only a fall-through or a branch entered it
        c = ran.get(n, {}).get("callers", "").split()
        return bool(c) and all(x.startswith("-(fall)") for x in c)

    rows = []
    for n in sorted(path, key=lambda n: (int(ran[n]["first_frame"]) if n in ran else 10**9,
                                         int(routines[n]["address"], 16))):
        r = routines[n]
        seen, ins, wr, gr, gw, bases = state(int(r["address"], 16), insns, order, labels, jlabels, tables)
        hw = r["file"].startswith(HARDWARE)
        rows.append(dict(name=n, file=r["file"], why=why[n], seen=seen, hw=hw, part=is_part(n),
                         c=c_status(n, r["file"], defs, tested), ins=ins, wr=wr, gr=gr, gw=gw, bases=bases,
                         notes=r["notes"], g=ran.get(n, {})))

    isa_all = defaultdict(lambda: [set(), 0])
    with open(d / "path.tsv", "w") as fo:
        fo.write("name\tfile\twhy\tclass\tc\tfile_instructions\tinstructions\tcalls\tfirst_frame\tcallers\t"
                 "inputs\twritten\tglobals_read\tglobals_written\tmemory_bases\tnotes\tops\n")
        for x in rows:
            ops = defaultdict(int)
            for v in x["seen"]:
                ops[decode(int(insns[v][3], 16))] += 1
            for o, k in ops.items():
                isa_all[o][0].add(x["name"])
                isa_all[o][1] += k
            cls = "hardware" if x["hw"] else "part" if x["part"] else "needs C"
            g = x["g"]
            fo.write("\t".join([x["name"], x["file"], x["why"], cls, x["c"], str(counts[x["file"]]),
                                str(len(x["seen"])), g.get("calls", "0"), g.get("first_frame", "-"),
                                g.get("callers", ""), " ".join(x["ins"]), " ".join(x["wr"]), " ".join(x["gr"]),
                                " ".join(x["gw"]), " ".join(x["bases"]), x["notes"],
                                " ".join("%s:%d" % kv for kv in sorted(ops.items()))]) + "\n")

    # the totals (the counts by class and by C status)
    def union(rs):
        u = set()
        for x in rs:
            u |= x["seen"]
        return u

    tot = {}

    def line(label, rs, key):
        u = union(rs)
        fs = sorted({insns[v][0] for v in u})
        tot[key] = {"routines": len(rs), "instructions": len(u), "files": len(fs),
                    "file_instructions": sum(counts[f] for f in fs)}
        print("%-44s %4d routines %6d instructions in %2d files (whole files: %6d)" % (
            label, len(rs), len(u), len(fs), sum(counts[f] for f in fs)))
        return u

    print("US hasm: %d files, %d .text instructions, %d glabels, %d entries" % (
        len(files), sum(counts.values()), len(glabels), len(routines)))
    print("ran: %d entries, of which %d parts (only fall-through or branch)" % (
        len(ran), sum(1 for x in rows if x["part"])))
    real = [x for x in rows if not x["part"]]
    print("static additions: %d by calls between routines, %d by jal in C that ran (%d C callers ran)" % (
        sum(1 for x in rows if x["why"].startswith("static (calls)")),
        sum(1 for x in rows if x["why"].startswith("static (C)")), len(cran)))
    line("routines on the path (parts in their routine)", real, "path")
    line("  hardware and traps (no C equivalent)", [x for x in real if x["hw"]], "hw")
    need = [x for x in real if not x["hw"]]
    un = line("  need a C equivalent", need, "need")
    line("    of which ran", [x for x in need if x["why"] == "ran"], "need_ran")
    line("    of which static only", [x for x in need if x["why"] != "ran"], "need_static")
    for st in ("T", "V", "C", "builtin", "no-op", "-"):
        line("    C status %s" % st, [x for x in need if x["c"] == st], "c_" + st)
    have = [x for x in need if x["c"] != "-"]
    u_have = union(have)
    no = [x for x in need if x["c"] == "-"]
    u_no = union(no) - u_have
    print("    without C, instructions not shared with a routine that has C: %d" % len(u_no))
    print("    column sum of 'instructions' for the rows without C (counts shared code twice): %d" % sum(
        len(x["seen"]) for x in no))
    ops = defaultdict(int)
    for v in un:
        ops[decode(int(insns[v][3], 16))] += 1
    yes = sorted(o for o in ops if o in MIPSFP)
    nos = sorted(o for o in ops if o not in MIPSFP)
    print("ISA of the routines that need C: %d instructions; %d in mipsfp.py: %s" % (len(ops), len(yes), " ".join(yes)))
    print("  %d to add: %s" % (len(nos), " ".join("%s:%d" % (o, ops[o]) for o in nos)))
    print("  mipsfp.py instructions not used on the path: %s" % " ".join(sorted(MIPSFP - set(ops))))
    print("ISA of the whole path (with hardware): %d instructions" % len(isa_all))
    tot.update(entries=len(routines), glabels=len(glabels), files=len(files), text=sum(counts.values()),
               ran=len(ran), parts=sum(1 for x in rows if x["part"]), c_ran=len(cran),
               static_calls=sum(1 for x in rows if x["why"].startswith("static (calls)")),
               static_c=sum(1 for x in rows if x["why"].startswith("static (C)")),
               no_c_unshared=len(u_no), no_c_column_sum=sum(len(x["seen"]) for x in no),
               isa=len(ops), isa_in=len(yes), isa_add=len(nos), isa_all=len(isa_all),
               isa_in_list=" ".join(yes), isa_add_list=" ".join("%s:%d" % (o, ops[o]) for o in nos))
    import json
    (d / "totals.json").write_text(json.dumps(tot, indent=1))
    print("computed jumps with no table and no loaded code label (returns in the routine's own register convention):")
    for x in need:
        regs = [n for n in x["notes"].split("; ") if n.startswith("jr ")]
        if regs and "table " not in x["notes"] and "label " not in x["notes"]:
            print("  %s: %s" % (x["name"], ", ".join(regs)))
    with open(d / "path.md", "w") as fo:
        fo.write("| Routine | File | Instr | Calls | First frame | Main callers | C |\n|---|---|---:|---:|---:|---|---|\n")
        for x in need:
            g = x["g"]
            callers = " ".join(c.split("(")[0] for c in g.get("callers", "").split()[:2] if not c.startswith("-"))
            fo.write("| %s | %s | %d | %s | %s | %s | %s |\n" % (
                x["name"], x["file"].split("/", 1)[1] if x["file"].startswith("game/") else x["file"],
                len(x["seen"]), "{:,}".format(int(g["calls"])) if g else "0 (static)", g.get("first_frame", "-"),
                callers or ("-" if g else x["why"].split(": ", 1)[1]), x["c"]))


if __name__ == "__main__":
    main()
