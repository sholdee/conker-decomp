#!/usr/bin/env python3
"""Usage: python3 -I tools/ugen-trace/patch_ugen.py UGEN_C

Adds trace prints to UGEN_C, the C that ido-static-recomp v1.2 makes from IDO 5.3's code generator
(`recomp.elf --conservative ido/5.3/usr/lib/ugen`). build-ugen.sh runs this script. The file is changed in place.
The prints change nothing in what ugen writes. They go to stderr, and only when the environment has UGEN_TRACE.

Trace lines (all numbers hex, except the node index and the counts):
  istr STORE ADDR OPC B33 COUNT   translate(), case Uistr (a store through a pointer). STORE is the store's tree
                                  node, ADDR its address operand, OPC and B33 the operand's opcode and its byte at
                                  +33 (the top three bits are the memory type: 1 M, 2 P, 3 R). COUNT is the length
                                  of ugen's list of cached loads and stores before the store.
  istr-kill                       the store cleared the list: the operand's memory type is not M or P (or the
                                  byte at 0x1001935c, a switch that is on in our -O2 builds, is 0).
  istr-vreg FOUND                 the operand's opcode is in the set that needs check_vreg(), and check_vreg()
                                  returned FOUND. 0 clears the list.
  istr-pass COUNT                 the end of the tests for an operand of type M or P. COUNT is the length of the
                                  list after them (after istr-vreg 0 the list is empty).
  node I ADDR OLD OPC B33         at the end of each function, one line per tree node in the order new_tree()
                                  gave them out. OLD is the byte at +33 that the node's memory held at that time
                                  (left there by an earlier function of the file). OPC and B33 are the node's
                                  final opcode and byte at +33.
  end N                           main() releases the tree memory of a function that had N nodes.
With -v, ugen itself writes the name of each function to stderr. ugt.py uses those names.

The anchors below are labels and statements of v1.2's output. If an anchor is missing or not unique, the script
stops and changes nothing.
"""
import re
import sys

MARK = "/* ugen-trace */"

HELPERS = MARK + r"""
#define UGT_LIST_COUNT 0x1001a508u /* ugen's count of cached loads and stores (one byte) */
#define UGT_MAX 400000
static int ugt_enabled = -1;
static unsigned ugt_nodes;
static uint32_t ugt_addr[UGT_MAX];
static uint8_t ugt_old33[UGT_MAX];
static int ugt_on(void) {
    if (ugt_enabled < 0) ugt_enabled = getenv("UGEN_TRACE") != NULL;
    return ugt_enabled;
}
static void ugt_new_node(uint8_t *mem, uint32_t node) {
    if (!ugt_on()) return;
    if (ugt_nodes < UGT_MAX) { ugt_addr[ugt_nodes] = node; ugt_old33[ugt_nodes] = MEM_U8(node + 33); }
    ugt_nodes++;
}
static void ugt_istr(uint8_t *mem, uint32_t store) {
    uint32_t op;
    if (!ugt_on()) return;
    op = MEM_U32(store + 0);
    fprintf(stderr, "istr %x %x %x %x %u\n", store, op, MEM_U8(op + 32), MEM_U8(op + 33), MEM_U8(UGT_LIST_COUNT));
}
static void ugt_vreg(uint32_t found) {
    if (ugt_on()) fprintf(stderr, "istr-vreg %u\n", found);
}
static void ugt_pass(uint8_t *mem) {
    if (ugt_on()) fprintf(stderr, "istr-pass %u\n", MEM_U8(UGT_LIST_COUNT));
}
static void ugt_kill(void) {
    if (ugt_on()) fprintf(stderr, "istr-kill\n");
}
static void ugt_end_function(uint8_t *mem) {
    unsigned i;
    if (!ugt_on()) return;
    for (i = 0; i < ugt_nodes && i < UGT_MAX; i++) {
        uint32_t n = ugt_addr[i];
        fprintf(stderr, "node %u %x %x %x %x\n", i, n, ugt_old33[i], MEM_U8(n + 32), MEM_U8(n + 33));
    }
    fprintf(stderr, "end %u\n", ugt_nodes);
    ugt_nodes = 0;
}
"""

# (function, anchor, text to put after the anchor)
EDITS = [
    ("f_new_tree", "MEM_U32(sp + 32) = v0;\n", "ugt_new_node(mem, v0);\n"),
    ("f_translate", "L448e40:\n", "ugt_istr(mem, s3);\n"),
    ("f_translate", "L448ed8:\n", "ugt_vreg(v0);\n"),
    ("f_translate", "L448ef0:\n", "ugt_pass(mem);\n"),
    ("f_translate", "L448efc:\n", "ugt_kill();\n"),
]
# main() frees the tree memory of each function with its only call of alloc_release: print the nodes first
BEFORE = [("f_main", "f_alloc_release(mem, sp, a0, a1);\n", "ugt_end_function(mem);\n")]


def body_span(text, func):
    """(start, end) of the definition of func: from its opening line to the next definition."""
    m = re.search(r"^static \w+ %s\(uint8_t \*mem[^;\n]*\{\n" % re.escape(func), text, re.M)
    if not m:
        raise SystemExit("%s: no definition found (not ido-static-recomp v1.2 output of ugen?)" % func)
    nxt = re.search(r"^static \w+ f_\w+\(uint8_t \*mem[^;\n]*\{\n", text[m.end():], re.M)
    return m.start(), m.end() + nxt.start() if nxt else len(text)


def find_once(text, func, anchor):
    start, end = body_span(text, func)
    at = text.find(anchor, start, end)
    if at < 0 or text.find(anchor, at + 1, end) >= 0:
        raise SystemExit("%s: anchor %r is %s" % (func, anchor.strip(), "missing" if at < 0 else "not unique"))
    return at


def patch(text):
    if MARK in text:
        raise SystemExit("this file already has the trace prints")
    if not text.startswith('#include "header.h"\n'):
        raise SystemExit('the file does not start with #include "header.h" (not ido-static-recomp output?)')
    inserts = []
    for func, anchor, add in EDITS:
        inserts.append((find_once(text, func, anchor) + len(anchor), add))
    for func, anchor, add in BEFORE:
        inserts.append((find_once(text, func, anchor), add))
    for at, add in sorted(inserts, reverse=True):
        text = text[:at] + add + text[at:]
    head = len('#include "header.h"\n')
    return text[:head] + HELPERS + text[head:]


def main(argv):
    if len(argv) != 1:
        sys.exit(__doc__)
    with open(argv[0]) as f:
        text = f.read()
    text = patch(text)
    with open(argv[0], "w") as f:
        f.write(text)


if __name__ == "__main__":
    main(sys.argv[1:])
