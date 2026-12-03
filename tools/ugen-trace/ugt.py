#!/usr/bin/env python3
"""Usage: python3 -I tools/ugen-trace/ugt.py TRACE [FUNC [FROM TO]]

Reads a ugen trace (trace.sh writes it as OUTDIR/ugen.trace; the lines are explained in patch_ugen.py).
- TRACE alone: one line per function of the file, in order: index, name, tree nodes, and the stores through a
  computed address that keep or clear ugen's list of cached loads and stores.
- TRACE FUNC: those stores of FUNC (a name, or an index from 0). For each: the index of the address operand's
  node, the opcode, the memory type that the node's memory held before (left by an earlier function), the
  function that left it, and the result. keep: later reads of an address-taken local in the same basic block use
  the register. kill: each read loads the local from the stack again.
- TRACE FUNC FROM TO: also the nodes FROM to TO - 1 of FUNC, with the byte that each node's memory held before.

Memory types (top three bits of a node's byte at +33): 0 none (or memory that no function used yet), 1 M (the
frame), 2 P (the parameters), 3 R (a register). A store through a computed address keeps the list only for M or P.
"""
import re
import sys

# The ucode opcodes in number order: the table of names in ugen itself (`strings ugen` lists them as uabs ...).
OPCODES = """abs add adj aent and aos asym bgn bgnb bsub cg1 cg2 chkh chkl chkn chkt cia clab clbd comm csym ctrl
cubd cup cvt cvtl dec def dif div dup end endb ent eof equ esym fill fjp fsym geq grt gsym hsym icuf idx iequ igeq
igrt ijp ilda ildv ileq iles ilod inc ineq init inn int ior isld isst istr istv ixa lab lbd lbdy lbgn lca lda ldap
ldc ldef ldsp lend leq les lex lnot loc lod lsym ltrm max min mod mov movv mpmv mpy mst mus neg neq nop not odd optn
par pdef pmov pop regs rem ret rlda rldc rlod rnd rpar rstr sdef sgs shl shr sign sqr sqrt ssym step stp str stsp
sub swp tjp tpeq tpge tpgt tple tplt tpne typ ubd ujp unal uni vreg xjp xor xpar mtag alia ildi isti irld irst ldrc
msym rcuf ksym osym irlv irsv""".split()
LOD = OPCODES.index("lod")
MEMORY_TYPES = ["-", "M", "P", "R", "4", "5", "6", "7"]

# ugen -v writes " NAME" with no line end before each function's lines, so a name can stand before a keyword.
LINE = re.compile(r"^(?:ugen:)?(?: (\S+?))?(istr-kill|istr-vreg|istr-pass|istr|node|end)(?: (.*))?$")


def opname(op):
    return OPCODES[op] if op < len(OPCODES) else "%#x" % op


def parse(lines):
    """The functions of a trace, in order: dicts with name (None without -v), nodes [(addr, old33, opcode, b33)]
    and stores [{store, addr, opcode, b33, count, result}] in the order translate() met them."""
    funcs, cur, name = [], {"nodes": [], "stores": []}, None
    for line in lines:
        m = LINE.match(line.rstrip("\n"))
        if not m:
            continue
        if m.group(1):
            name = m.group(1)
        word, rest = m.group(2), (m.group(3) or "").split()
        if word == "istr":
            store, addr, op, b33 = (int(x, 16) for x in rest[:4])
            cur["stores"].append({"store": store, "addr": addr, "opcode": op, "b33": b33,
                                  "count": int(rest[4]), "result": None})
        elif word == "istr-kill":
            cur["stores"][-1]["result"] = "kill"
        elif word == "istr-vreg":
            if int(rest[0]) == 0:
                cur["stores"][-1]["result"] = "kill"
        elif word == "istr-pass":
            if cur["stores"][-1]["result"] is None:
                cur["stores"][-1]["result"] = "keep"
        elif word == "node":
            cur["nodes"].append(tuple(int(x, 16) for x in rest[1:5]))
        elif word == "end":
            cur["name"] = name
            funcs.append(cur)
            cur, name = {"nodes": [], "stores": []}, None
    return funcs


def owner(funcs, fi, i):
    """The index of the function whose node i the memory of node i of function fi held: the last earlier
    function with more than i nodes. None: no earlier function reached that far (fresh memory)."""
    for g in range(fi - 1, -1, -1):
        if len(funcs[g]["nodes"]) > i:
            return g
    return None


def computed_stores(funcs, fi):
    """The stores of function fi whose address operand is not a plain load, one per operand node:
    (node index, operand opcode, old memory type, owner index, result)."""
    f = funcs[fi]
    index = {n[0]: i for i, n in enumerate(f["nodes"])}
    out, seen = [], set()
    for s in f["stores"]:
        if s["opcode"] == LOD or s["addr"] in seen:
            continue
        seen.add(s["addr"])
        i = index.get(s["addr"])
        old = f["nodes"][i][1] >> 5 if i is not None else None
        out.append((i, opname(s["opcode"]), old, owner(funcs, fi, i) if i is not None else None, s["result"]))
    return out


def find(funcs, key):
    if key.isdigit():
        if int(key) >= len(funcs):
            raise SystemExit("%s: the trace has %d functions" % (key, len(funcs)))
        return int(key)
    for i, f in enumerate(funcs):
        if f["name"] == key:
            return i
    raise SystemExit("%s: not in this trace (run ugen with -v for the names, or give an index)" % key)


def label(funcs, g):
    return "fresh memory" if g is None else "from %d %s" % (g, funcs[g]["name"] or "")


def main(argv):
    if len(argv) not in (1, 2, 4) or argv[0].startswith("-"):
        sys.exit(__doc__)
    with open(argv[0], encoding="latin-1") as fh:
        funcs = parse(fh)
    if not funcs:
        sys.exit("%s: no functions (a trace needs UGEN_TRACE in ugen's environment)" % argv[0])
    if len(argv) == 1:
        for i, f in enumerate(funcs):
            results = [r for *_, r in computed_stores(funcs, i)]
            print("%3d %-36s %5d nodes  keep %d  kill %d" % (i, f["name"] or "?", len(f["nodes"]),
                                                            results.count("keep"), results.count("kill")))
        return
    fi = find(funcs, argv[1])
    f = funcs[fi]
    print("%d %s: %d nodes" % (fi, f["name"] or "?", len(f["nodes"])))
    print("stores through a computed address (node, opcode, old memory type, result):")
    for i, op, old, g, result in computed_stores(funcs, fi):
        print("  node %-5s %-5s old %s (%s) -> %s" % (i, op, "?" if old is None else MEMORY_TYPES[old],
                                                     label(funcs, g), result))
    if len(argv) == 4:
        for i in range(int(argv[2]), min(int(argv[3]), len(f["nodes"]))):
            addr, old, op, b33 = f["nodes"][i]
            print("  %5d %08x old %02x (%s, %s)  now %-5s %02x" % (
                i, addr, old, MEMORY_TYPES[old >> 5], label(funcs, owner(funcs, fi, i)), opname(op), b33))


if __name__ == "__main__":
    main(sys.argv[1:])
