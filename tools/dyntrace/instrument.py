#!/usr/bin/env python3
"""instrument.py: apply the dyntrace edits to a COPY of the tree (never to your working tree).

  instrument.py TREE --funcs FUNCS.txt [--probes PROBES.tsv] [--stub FUNC ...] --map OUT.tsv

Edits, all made with plain text changes to the C sources of TREE/conker/src:
  - the runtime: runtime.c and warp.c are appended to the last C file of the game segment and runtime.s
    to the last asm file, so no file is added to the link;
  - the warp and the anti-tamper checks off (levelpatch.py, which tools/shifttest uses too): when the
    emulator front end wrote a level into the warp mailbox (m64run.py --poke), the game's front end
    starts a one-player game there on its first menu frame; without a level in the mailbox the game
    boots as usual;
  - an entry hook in each function of FUNCS.txt (one name per line, '#' comments):
    `int dyn_t_ = dyn_hit(ID, ARG, FLAGS);` as the first declaration of the body. ARG is the first
    parameter when it is an integer or a pointer, else 0. FLAGS bit 0: the first parameter is an Actor *.
    For a function with --stub, the hook is in the wrapper that keeps the function's name;
  - probes (PROBES.tsv: function, where, tag, expressions): `dyn_log(TAG, e1, e2, e3, e4)` at the entry
    of the function ("entry"), or before ("before:TEXT") or after ("after:TEXT") the first line of the
    function that contains TEXT. A tag written uTAG calls dyn_logu instead: it counts each distinct
    (level, tag, e1..e4) and logs only the first call of each (tally.py reads the counts).
    Expressions may use dyn_peek8(p, off), dyn_peek32(p, off), dyn_caller() (the return address of the
    probed function), dyn_actorKey(actor), dyn_ownerKey(actor), dyn_ctx(actor), dyn_anim(actor),
    dyn_source(actor) and dyn_hitTable(a, v, t) (runtime.c).
    An entry probe runs before the entry hook (dyn_hit), so it sees the state at the call.
    A tag of "-" inserts the expression as a plain statement instead (before: or after: only), for
    the hooks of the census and focus modes (census.tsv, focus.tsv); at the entry, the expression becomes the
    initializer of a variable. --probes can be given more than once;
  - stubs (--stub): the function returns at once when the stub switch is on (ablation; void functions).
  - more trace code (--append FILE.c): added after runtime.c. Probes can call its `s32 dyn_NAME(` functions.
OUT.tsv maps each id to its function and file (report.py reads it).
"""
import argparse
import re
import sys
from pathlib import Path

import levelpatch

HERE = Path(__file__).resolve().parent
INT_TYPES = {"s8", "u8", "s16", "u16", "s32", "u32", "int", "char", "short", "long", "unsigned", "signed",
             "uint", "u_int", "bool", "enum", "Actor"}
FLOAT_TYPES = {"f32", "f64", "float", "double"}


def die(msg):
    sys.exit("instrument: " + msg)


def find_def(src, name):
    """(start of the definition, index of the body's '{', parameter text, K&R declarations) or None."""
    for m in re.finditer(r"^[A-Za-z_][^;{}()]*\b%s\s*\(" % re.escape(name), src, re.M):
        i = m.end()
        depth = 1
        while depth:
            c = src[i]
            depth += (c == "(") - (c == ")")
            i += 1
        params = src[m.end():i - 1]
        j = i
        while src[j].isspace():
            j += 1
        if src[j] in ";,=)":  # a prototype or a call
            continue
        j = src.index("{", j)  # ANSI: '{' is next; K&R: the parameter declarations come first
        return m.start(), j, params, src[i:j]
    return None


def first_param(params, knr):
    """(expression for ARG, FLAGS) for the first parameter."""
    p = params.split(",")[0].strip()
    if not p or p == "void" or p == "...":
        return "0", 0
    if re.fullmatch(r"[A-Za-z_]\w*", p):  # K&R: the type is in the declarations before the body
        m = re.search(r"([^;]*?\b%s\b[^;,]*)[;,]" % re.escape(p), knr)
        p = m.group(1).strip() if m else "int " + p
    if "(" in p:  # a function pointer
        name = re.search(r"\(\s*\*\s*(\w+)", p).group(1)
        return "(int)%s" % name, 0
    m = re.search(r"(\w+)\s*(\[[^\]]*\])?\s*$", p)
    if not m:
        return "0", 0
    name = m.group(1)
    tokens = re.findall(r"\w+", p[:m.start(1)])
    if "*" in p or m.group(2):
        return "(int)%s" % name, int(tokens[-1:] == ["Actor"] and p.count("*") == 1)
    if any(t in FLOAT_TYPES for t in tokens):
        return "0", 0
    if any(t in INT_TYPES for t in tokens) or tokens:
        return "(int)%s" % name, 0
    return "0", 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("tree", type=Path)
    ap.add_argument("--funcs", type=Path)
    ap.add_argument("--probes", type=Path, action="append", default=[])
    ap.add_argument("--stub", action="append", default=[])
    ap.add_argument("--map", type=Path, required=True)
    ap.add_argument("--define", action="append", default=[], help="a DYN_MODE_* macro for runtime.c")
    ap.add_argument("--append", type=Path, action="append", default=[],
                    help="a C file to add after runtime.c (more trace code, for example tools/fidelity/fidelity.c); "
                         "its `s32 dyn_NAME(` functions can be called from probes")
    a = ap.parse_args()
    srcdir = a.tree / "conker/src"
    if (a.tree / ".git").exists() or not (a.tree / ".dyntrace-copy").exists():
        die("%s is not a dyntrace copy of the tree (dyntrace.sh makes one)" % a.tree)

    funcs = []
    if a.funcs:
        for line in a.funcs.read_text().splitlines():
            line = line.split("#")[0].strip()
            if line:
                funcs.append(line.split()[0])
    probes = []
    for pf in a.probes:
        for line in pf.read_text().splitlines():
            if not line.strip() or line.startswith("#"):
                continue
            f, where, tag, exprs = (line.split("\t") + ["", "", ""])[:4]
            if tag.strip() == "-":  # a plain statement (at the entry: an expression, the initializer of a variable)
                probes.append((f.strip(), where.strip(), None, [exprs.strip()]))
                continue
            ex = [e.strip() for e in exprs.split(";") if e.strip()] if exprs else []
            ex = (ex + ["0"] * 4)[:4]
            tag = tag.strip()
            fn = "dyn_log"
            if tag.startswith("u"):  # distinct events: dyn_logu counts each distinct tuple, logs the first
                fn, tag = "dyn_logu", tag[1:]
            probes.append((f.strip(), where.strip(), (int(tag, 0), fn), ex))

    # where is each function defined?
    wanted = set(funcs) | {p[0] for p in probes} | set(a.stub)
    where = {}
    for path in sorted(srcdir.rglob("*.c")):
        text = path.read_text(errors="replace")
        for f in list(wanted - set(where)):
            if f in text and find_def(text, f):
                where[f] = path
    missing = wanted - set(where)
    if missing:
        die("no C definition found for: " + " ".join(sorted(missing)))

    # the functions of the --append files, declared like the runtime's own (K&R, int)
    extra_decls = "".join("int %s();\n" % n for pf in a.append
                          for n in re.findall(r"^s32 (dyn_\w+)\(", pf.read_text(), re.M))
    edits = {}  # path -> list of (index, text to insert)
    rows = []
    hooks = {}  # function -> its entry hook statement
    for i, f in enumerate(funcs):
        path = where[f]
        text = path.read_text(errors="replace")
        _, brace, params, knr = find_def(text, f)
        arg, flags = first_param(params, knr)
        hooks[f] = " int dyn_t_ = dyn_hit(%d, %s, %d);" % (i, arg, flags)
        if f not in a.stub:  # a stubbed function gets its hook in the wrapper (below)
            edits.setdefault(path, []).append((brace + 1, hooks[f]))
        rows.append("%d\t%s\t%s\t%s" % (i, f, path.relative_to(srcdir), arg))
    for f, wh, tag, ex in probes:
        path = where[f]
        text = path.read_text(errors="replace")
        start, brace, _, _ = find_def(text, f)
        if tag is None:
            call = ex[0]
        else:
            tag, fn = tag
            call = "%s(%d, (int)(%s), (int)(%s), (int)(%s), (int)(%s))" % ((fn, tag) + tuple(ex))
        if wh == "entry":
            var = "dyn_s%d_" % len(edits.get(path, [])) if tag is None else "dyn_p%d_" % tag
            edits.setdefault(path, []).append((brace + 1, " int %s = %s;" % (var, call)))
            continue
        mode, _, needle = wh.partition(":")
        # the body ends at the first line that is a lone '}' at column 0
        end = text.index("\n}", brace)
        k = text.find(needle, brace, end)
        if mode not in ("before", "after") or k < 0:
            die("probe %s: no line with %r in its body" % (f, needle))
        if mode == "before":
            at = text.rindex("\n", 0, k) + 1
        else:
            at = text.index("\n", k) + 1
        edits.setdefault(path, []).append((at, "%s;\n" % call))
    renames = []
    for k, f in enumerate(a.stub):
        path = where[f]
        text = path.read_text(errors="replace")
        start, brace, params, knr = find_def(text, f)
        if knr.strip() or not re.match(r"(static\s+)?void\s", text[start:brace]):
            die("--stub %s: only void functions with ANSI parameters" % f)
        names = [] if params.strip() in ("", "void") else \
            [re.search(r"(\w+)\s*(\[[^\]]*\])?\s*$", q).group(1) for q in params.split(",")]
        end = text.index("\n}", brace) + 2
        # the wrapper keeps the name, so the callers and the hits of a hooked function stay right with the
        # stub on or off
        wrapper = ("\n%s(%s) {%s if (*(volatile u16 *)0x80400030 == 0x5354 && (*(volatile u16 *)0x80400032 & %d))"
                   " return; %s_dyn_orig(%s); }\n" % (text[start:brace].strip().rsplit("(", 1)[0],
                                                     params, hooks.get(f, ""), 1 << k, f, ", ".join(names)))
        edits.setdefault(path, []).append((end, wrapper))
        renames.append((path, f))
        rows.append("stub%d\t%s\t%s\tbit 0x%x" % (k, f, path.relative_to(srcdir), 1 << k))

    for path, ins in edits.items():
        text = path.read_text(errors="replace")
        for at, s in sorted(ins, key=lambda x: -x[0]):
            text = text[:at] + s + text[at:]
        for rpath, f in renames:  # the stubbed definition gets a new name; the wrapper keeps the old one
            if rpath == path:
                m = re.compile(r"\b%s\s*\(" % re.escape(f)).search(text, find_def(text, f)[0])
                text = text[:m.start()] + f + "_dyn_orig(" + text[m.end():]
        text = ("int dyn_hit();\nint dyn_log();\nint dyn_logu();\nint dyn_peek8();\nint dyn_peek32();\n"
                "int dyn_frame();\nint dyn_hidden();\nint dyn_focusCamera();\nint dyn_caller();\n"
                "int dyn_actorKey();\nint dyn_ownerKey();\nint dyn_ctx();\nint dyn_hitTable();\n"
                "int dyn_actionsFrame();\nint dyn_anim();\nint dyn_source();\nint dyn_hitApply();\n"
                "int dyn_hitResolve();\nint dyn_hitScripted();\nint dyn_playerAnim();\nint dyn_timedEvent();\n"
                "int dyn_scriptOp();\nint dyn_galleryFrame();\n" + extra_decls + text)
        path.write_text(text)

    # the warp (entry 3 of gFrontEndStateHandlers -> dyn_menuPagesHook) and the anti-tamper checks off
    _, menu_pages = levelpatch.apply_warp(srcdir)
    levelpatch.disable_tamper(srcdir)

    # the runtime
    cfile, sfile = levelpatch.last_files(a.tree)
    with open(srcdir / cfile, "a") as f:
        f.write("".join("\n#define %s 1\n" % d for d in a.define))
        f.write((HERE / "runtime.c").read_text())
        for pf in a.append:
            f.write("\n" + pf.read_text())
        f.write(levelpatch.warp_source(menu_pages))
    with open(srcdir / sfile, "a") as f:
        f.write((HERE / "runtime.s").read_text())

    a.map.write_text("id\tfunction\tfile\targ\n" + "".join(r + "\n" for r in rows))
    print("instrument: %d entry hooks, %d probes, %d stubs, anti-tamper off, warp in gFrontEndStateHandlers[3], "
          "runtime in %s and %s" % (len(funcs), len(probes), len(a.stub), cfile, sfile))


if __name__ == "__main__":
    main()
