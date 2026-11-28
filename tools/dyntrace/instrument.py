#!/usr/bin/env python3
"""instrument.py: apply the dyntrace edits to a COPY of the tree (never to your working tree).

  instrument.py TREE --funcs FUNCS.txt [--probes PROBES.tsv] [--stub FUNC ...] --map OUT.tsv

Edits, all made with plain text changes to the C sources of TREE/conker/src:
  - the runtime: runtime.c is appended to the last C file of the game segment and runtime.s to the
    last asm file, so no file is added to the link;
  - the warp: when the emulator front end wrote a level into the warp mailbox (m64run.py --poke),
    the game's front end starts a one-player game there on its first menu frame, the way its menu
    starts a saved game; without a level in the mailbox the game boots as usual;
  - an entry hook in each function of FUNCS.txt (one name per line, '#' comments):
    `int dyn_t_ = dyn_hit(ID, ARG, FLAGS);` as the first declaration of the body. ARG is the first
    parameter when it is an integer or a pointer, else 0. FLAGS bit 0: the first parameter is an Actor *.
    For a function with --stub, the hook is in the wrapper that keeps the function's name;
  - probes (PROBES.tsv: function, where, tag, expressions): `dyn_log(TAG, e1, e2, e3, e4)` at the entry
    of the function ("entry"), or before ("before:TEXT") or after ("after:TEXT") the first line of the
    function that contains TEXT. Expressions may use dyn_peek8(p, off) and dyn_peek32(p, off).
    An entry probe runs before the entry hook (dyn_hit), so it sees the state at the call;
  - stubs (--stub): the function returns at once when the stub switch is on (ablation; void functions);
  - the seven anti-tamper checks are switched off: they checksum code, and moved code fails them.
OUT.tsv maps each id to its function and file (report.py reads it).
"""
import argparse
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
INT_TYPES = {"s8", "u8", "s16", "u16", "s32", "u32", "int", "char", "short", "long", "unsigned", "signed",
             "uint", "u_int", "bool", "enum", "Actor"}
FLOAT_TYPES = {"f32", "f64", "float", "double"}
# the expected sums of the anti-tamper checks (save_checkCodeTamper and six more in effect and particle code)
TAMPER_SUMS = ["0xBFC924E3", "0xB4E42D60", "0xA3C35D52", "0x79844C6B", "0x3843095E", "0x80D2D760", "0x0330C820"]
TAMPER = re.compile(r"(\bif \()([\w.]+ != (?:%s))(?=\))" % "|".join(TAMPER_SUMS))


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


def last_files(tree):
    """The last C file and the last asm file of the game segment (paths under conker/src)."""
    yaml = (tree / "conker/conker.us.yaml").read_text()
    seg = yaml[yaml.index("  - name:  game\n"):yaml.index("  - name:  game_data")]
    c = re.findall(r"- \[0x[0-9A-Fa-f]+, c, ([\w/]+)\]", seg)
    s = re.findall(r"- \[0x[0-9A-Fa-f]+, hasm, ([\w/]+)\]", seg)
    return c[-1] + ".c", s[-1] + ".s"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("tree", type=Path)
    ap.add_argument("--funcs", type=Path)
    ap.add_argument("--probes", type=Path)
    ap.add_argument("--stub", action="append", default=[])
    ap.add_argument("--map", type=Path, required=True)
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
    if a.probes:
        for line in a.probes.read_text().splitlines():
            if not line.strip() or line.startswith("#"):
                continue
            f, where, tag, exprs = (line.split("\t") + ["", "", ""])[:4]
            ex = [e.strip() for e in exprs.split(";") if e.strip()] if exprs else []
            ex = (ex + ["0"] * 4)[:4]
            probes.append((f.strip(), where.strip(), int(tag, 0), ex))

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
        call = "dyn_log(%d, (int)(%s), (int)(%s), (int)(%s), (int)(%s))" % ((tag,) + tuple(ex))
        if wh == "entry":
            edits.setdefault(path, []).append((brace + 1, " int dyn_p%d_ = %s;" % (tag, call)))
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
        text = "int dyn_hit();\nint dyn_log();\nint dyn_peek8();\nint dyn_peek32();\n" + text
        path.write_text(text)

    # the warp: entry 3 of gFrontEndStateHandlers (the menu pages) becomes dyn_menuPagesHook (runtime.c).
    # Only a data word changes, so no code moves for it. On the front end's first menu frame, the hook
    # starts a one-player game the way the menu does for a saved game: a fade (gFrontEndState 7), then
    # save_startSavedGame.
    fe = srcdir / "game/Save/FrontEnd/frontend.c"
    text = fe.read_text()
    old = "    save_updatePauseMenu, func_151DE81C, func_151DE8E8, save_updateMenuPages,"
    if text.count(old) != 1:
        die("the warp: gFrontEndStateHandlers was not found in " + str(fe))
    text = text.replace(old, old.replace("save_updateMenuPages", "dyn_menuPagesHook"))
    fe.write_text("void dyn_menuPagesHook(void);\n" + text)

    # the anti-tamper checks: seven places checksum code (or read the ROM) and break the game when the sum
    # differs. Moved code changes the sums (jal targets), so the copy switches every check off.
    n = 0
    for path in sorted(srcdir.rglob("*.c")):
        text = path.read_text(errors="replace")
        new, k = TAMPER.subn(r"\1(0 && \2)", text)
        if k:
            path.write_text(new)
            n += k
    if n != len(TAMPER_SUMS):
        die("the anti-tamper checks: %d of %d found" % (n, len(TAMPER_SUMS)))

    # the runtime
    cfile, sfile = last_files(a.tree)
    with open(srcdir / cfile, "a") as f:
        f.write((HERE / "runtime.c").read_text())
    with open(srcdir / sfile, "a") as f:
        f.write((HERE / "runtime.s").read_text())

    a.map.write_text("id\tfunction\tfile\targ\n" + "".join(r + "\n" for r in rows))
    print("instrument: %d entry hooks, %d probes, %d stubs, anti-tamper off, warp in gFrontEndStateHandlers[3], runtime in %s and %s"
          % (len(funcs), len(probes), len(a.stub), cfile, sfile))


if __name__ == "__main__":
    main()
