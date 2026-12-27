#!/usr/bin/env python3
"""Write the port's reader of the oracle's state list (port/oracle/state.us.tsv; port/oracle/README.md,
"The state list").

    genstate.py STATE_TSV OUT_C

OUT_C defines port_stateCount, port_stateCrc, port_stateTypes[], the record buffers port_stateValues[] and
port_stateMasks[] (sized from the list) and port_stateRead(values, masks), which
reads every entry as the trace code does: the entry's bytes, zero-extended to 32 bits (an f32 is its bits),
or 0 and the entry's bit in the invalid mask when its guard does not point into the N64 RAM. The C compiler
resolves the addresses and field offsets from the game's own headers, as `oracle.py gen` does for the trace
code: nothing is written by hand. The file is a build output, not a tracked file.

A guard points into the heap, and the heap aligns a block of alignment class 0 to 4 bytes only: at 64 bits a struct
with a pointer is 8-aligned, so it can sit at 4 mod 8 (movement_obj[0].mv, an ActorCtl). The reader reads each
guarded entry through the guard's type with 4-byte alignment (GUARD_ALIGN). The entry's expression starts with its
guard (README.md, "The state list").

A few declarations of the list describe a big-endian view of a variable that the port defines in host order
(BYTE_ORDER_VIEWS). The port reads the same value through its own type.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "oracle"))
import oracle  # noqa: E402  (read_state: the list's entries and its CRC, as the recorder computes them)
import orc  # noqa: E402

# declaration of the list -> (the port's declaration, {expression of the list: the port's expression})
BYTE_ORDER_VIEWS = {
    # rand64.s keeps a u64; the list reads it as two words, high word first (big-endian)
    "extern u32 gRandomState[];": ("extern u64 gRandomState;", {
        "gRandomState[0]": "(u32)(gRandomState >> 32)",
        "gRandomState[1]": "(u32)gRandomState",
    }),
}
CASTS = {"u8": "(u32)(u8)", "s8": "(u32)(u8)", "u16": "(u32)(u16)", "s16": "(u32)(u16)", "u32": "(u32)",
         "s32": "(u32)"}
# the alignment of a heap block of alignment class 0 (allocator.c, heap_alloc): the least that a guard has
GUARD_ALIGN = 4


def guarded(expr, guard, view):
    """expr read through `view`, the guard's type with GUARD_ALIGN: the guard at the start becomes a cast of it."""
    rest = expr[len(guard):]
    if not expr.startswith(guard) or not rest.startswith(("->", "[")):
        sys.exit(f"genstate.py: the expression {expr} does not start with its guard {guard}")
    return f"((const {view} *)({guard})){rest}"


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__.split("\n\n")[1].strip())
    entries, crc = oracle.read_state(Path(sys.argv[1]))
    decls, views = [], {}
    for e in entries:
        d = e["decl"]
        if d in BYTE_ORDER_VIEWS:
            d, v = BYTE_ORDER_VIEWS[d]
            views.update(v)
        if d != "-" and d not in decls:
            decls.append(d)
    guards = list(dict.fromkeys(e["guard"] for e in entries if e["guard"] != "-"))
    views_of_guards = {g: f"port_stateGuard{i}" for i, g in enumerate(guards)}
    n = len(entries)
    c = ["/* Written by port/tools/genstate.py from port/oracle/state.us.tsv. Do not edit. */",
         "#include <stdint.h>", "#include <ultra64.h>", '#include "structs.h"', '#include "version.h"', '#include "conker/mp3.h"',
         '#include "conker/actor.h"', '#include "conker/game.h"', '#include "conker/save.h"', '#include "port/memory.h"',  # the roots that the trace code declares (-)
         *decls, "s32 dyn_orLiveActors(void);", "",
         f"/* Each guard's type with {GUARD_ALIGN}-byte alignment, the least that the heap gives a block (port/tools/genstate.py). */",
         *(f"typedef __typeof__(*({g})) {v} __attribute__((aligned({GUARD_ALIGN})));" for g, v in views_of_guards.items()),
         "",
         f"const unsigned port_stateCount = {n};", f"const unsigned port_stateCrc = 0x{crc:08X}u;",
         "const unsigned char port_stateTypes[] = {" + ", ".join(str(orc.TYPES[e["type"]]) for e in entries) + "};",
         "/* The buffers of one STATE record, sized from the list: the list has no length limit. */",
         f"u32 port_stateValues[{n}];", f"u32 port_stateMasks[{orc.state_masks(n)}];",
         "", "extern char _end[]; /* the end of the program's data, which is linked from PORT_H + 0x80800000 (ADR 0012) */",
         "", "/* An N64 RAM address, or the address of a host global: the port's copy of a game global in RAM. */",
         "static int inRam(const void *p) {",
         "    return (uintptr_t)p - PORT_H - 0x80000000u < 0x800000u || ((uintptr_t)p >= PORT_H + 0x80800000u && (uintptr_t)p < (uintptr_t)_end);",
         "}", "",
         "static u32 bits(f32 f) {", "    union {", "        f32 f;", "        u32 u;", "    } v;", "    v.f = f;",
         "    return v.u;", "}", "", "void port_stateRead(u32 *values, u32 *masks) {"]
    c += [f"    masks[{i}] = 0;" for i in range(orc.state_masks(n))]
    for i, e in enumerate(entries):
        expr = views.get(e["expr"], e["expr"])
        if e["guard"] != "-":
            expr = guarded(expr, e["guard"], views_of_guards[e["guard"]])
        read = f"bits({expr})" if e["type"] == "f32" else f"{CASTS[e['type']]}({expr})"
        c.append(f"    /* {i} {e['name']} */")
        if e["guard"] == "-":
            c.append(f"    values[{i}] = {read};")
        else:
            c += [f"    if (inRam({e['guard']})) {{", f"        values[{i}] = {read};", "    } else {",
                  f"        values[{i}] = 0;", f"        masks[{i // 32}] |= 1u << {i % 32};", "    }"]
    c += ["}", ""]
    Path(sys.argv[2]).write_text("\n".join(c))
    return 0


if __name__ == "__main__":
    sys.exit(main())
