"""rules.py - the rewrite rules of the idiom stage (tools/idiom/idiom.py) and what they stand on.

Two kinds of rule give the variants of a function:
  - declarative rules: rules/rewrite.yml, ast-grep rules with a `fix` (one YAML document each);
  - procedural rules: the functions below marked @prule. They read the function as a tree of ast-grep
    node matches (rules/queries.yml, one query per tree-sitter-c node kind) and return text edits.
A third kind works on the whole file, not on one function: layout.py, run by `idiom.py layout`.
A rule id is `<family>.<variant>`. Every rule names the asm-diff symptoms it is for and where the idiom
comes from (tools/ido_cookbook.md, tools/MATCHING.md, or a note in $CONKER_WS/permuter-results).

A rule writes only forms that a programmer writes: no pad, no unused local, no empty statement, no goto label
(a case label is natural code), no cast, no volatile, no copy of a local or a parameter, no statement written
twice. Rules that did not change IDO's output in the pilot (operand order and spelling) are off by default
(`# default: off` in the YAML, default=False here); `idiom.py run --all-rules` turns them on.

This module needs no build and no ROM. Only probe_types() runs a command, through ctx["crun"].
"""
import collections
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
RULES = HERE / "rules" / "rewrite.yml"
QUERIES = HERE / "rules" / "queries.yml"
ASTGREP_VERSION = "0.51.3"   # the version the rules were written and measured with (tools/idiom/README.md)
SYMPTOMS = ("frame", "stack", "regalloc", "reorder", "insdel", "branch")


# ----------------------------------------------------------------------------- ast-grep
def astgrep():
    """Path of the ast-grep binary: $CONKER_ASTGREP, else `ast-grep` on PATH, else ~/.local/bin/ast-grep.

    /usr/bin/sg is not looked for: on most Linux systems that name is the shadow-utils tool."""
    for cand in (os.environ.get("CONKER_ASTGREP"), shutil.which("ast-grep"), str(Path.home() / ".local/bin/ast-grep")):
        if cand and Path(cand).exists():
            return cand
    sys.exit(f"ast-grep {ASTGREP_VERSION} not found: see tools/idiom/README.md, \"Install\"")


def astgrep_version(binary=None):
    out = subprocess.run([binary or astgrep(), "--version"], capture_output=True, text=True).stdout
    m = re.search(r"(\d+\.\d+\.\d+)", out)
    return m.group(1) if m else None


def ag_scan(rulefile, text, tmpdir):
    """Every match of the rules of rulefile in text, as ast-grep's JSON objects."""
    f = Path(tmpdir) / "scan.c"
    f.write_text(text, encoding="latin-1")
    p = subprocess.run([astgrep(), "scan", "-r", str(rulefile), "--json=stream", str(f)], capture_output=True)
    out = []
    for line in p.stdout.decode("latin-1").splitlines():
        if line.startswith("{"):
            out.append(json.loads(line))
    return out


def query_nodes(text, tmpdir):
    """[(kind, start, end)] of the queried node kinds in text: the input of Tree."""
    out = []
    for m in ag_scan(QUERIES, text, tmpdir):
        r = m["range"]["byteOffset"]
        out.append((m["ruleId"][2:], r["start"], r["end"]))
    return out


class N:
    __slots__ = ("kind", "s", "e", "parent", "kids", "t")

    def __init__(self, kind, s, e, t):
        self.kind, self.s, self.e, self.t = kind, s, e, t
        self.parent, self.kids = None, []

    @property
    def text(self):
        return self.t.text[self.s:self.e]

    def anc(self, *kinds):
        n = self.parent
        while n is not None and n.kind not in kinds:
            n = n.parent
        return n

    def __repr__(self):
        return f"<{self.kind} {self.s}:{self.e} {self.text[:30]!r}>"


BLOCKS = ("compound_statement", "case_statement")


class Tree:
    """A partial tree of the function: the nodes of the queried kinds, nested by byte range."""

    def __init__(self, text, tmpdir=None, nodes=None):
        """nodes: [(kind, start, end)] as query_nodes() returns them (a test passes a recorded list)."""
        self.text = text
        nodes = [N(k, s, e, self) for k, s, e in (query_nodes(text, tmpdir) if nodes is None else nodes)]
        order = {k: i for i, k in enumerate(["function_definition", "compound_statement"])}
        nodes.sort(key=lambda n: (n.s, -n.e, order.get(n.kind, 9)))
        stack = []
        for n in nodes:
            while stack and not (stack[-1].s <= n.s and n.e <= stack[-1].e):
                stack.pop()
            if stack:
                n.parent = stack[-1]
                stack[-1].kids.append(n)
            stack.append(n)
        self.nodes = nodes
        self.by = collections.defaultdict(list)
        for n in nodes:
            self.by[n.kind].append(n)
        fd = self.by["function_definition"]
        self.fdef = fd[0] if fd else N("function_definition", 0, len(text), self)
        tops = [n for n in self.by["compound_statement"] if n.anc("compound_statement") is None]
        self.body = max(tops, key=lambda n: n.e - n.s) if tops else None

    def line_span(self, s, e):
        ls = self.text.rfind("\n", 0, s) + 1
        le = self.text.find("\n", e)
        le = len(self.text) if le < 0 else le + 1
        clean = self.text[ls:s].strip() == "" and self.text[e:le].strip() == ""
        return ls, le, clean

    def indent(self, pos):
        ls = self.text.rfind("\n", 0, pos) + 1
        m = re.match(r"[ \t]*", self.text[ls:])
        return m.group(0)

    def lineno(self, pos):
        return self.text.count("\n", 0, pos) + 1

    def stmt_anc(self, n):
        """The statement that holds n and is a direct child of a block."""
        while n.parent is not None and n.parent.kind not in BLOCKS:
            n = n.parent
        return n if n.parent is not None else None

    def idents(self, name):
        return [n for n in self.by["identifier"] if n.text == name]


DECL_RE = re.compile(
    r"^(?P<type>(?:(?:const|unsigned|signed|struct|union|enum)\s+)*[A-Za-z_]\w*(?:\s+(?:int|char|short|long))*)\s*"
    r"(?P<ptr>\**)\s*(?P<name>[A-Za-z_]\w*)\s*(?P<arr>(?:\[[^\]]*\])*)\s*(?:=\s*(?P<init>.+?))?;$", re.S)


class Decl:
    def __init__(self, node, m):
        self.node = node
        self.type, self.ptr, self.name, self.arr, self.init = (m.group(k) or "" for k in ("type", "ptr", "name", "arr", "init"))
        self.block = node.parent


def decls(T):
    """Parsed single-declarator local declarations (direct children of a compound statement)."""
    out = []
    for d in T.by["declaration"]:
        if d.parent is None or d.parent.kind != "compound_statement":
            continue
        tx = d.text
        if re.match(r"\s*(static|extern|typedef|register)\b", tx):
            continue
        depth0 = re.sub(r"\([^()]*\)|\[[^\]]*\]|\{[^{}]*\}", "", tx)
        if "," in depth0.split("=")[0]:
            continue
        m = DECL_RE.match(tx)
        if m:
            out.append(Decl(d, m))
    return out


def unique_names(T, ds):
    c = collections.Counter(d.name for d in ds)
    params = {n.text for p in T.by["parameter_declaration"] for n in T.by["identifier"] if p.s <= n.s and n.e <= p.e}
    return {d.name: d for d in ds if c[d.name] == 1 and d.name not in params}


def uses(T, d):
    return [n for n in T.idents(d.name) if not (d.node.s <= n.s and n.e <= d.node.e)]


def is_lhs(n):
    p = n.parent
    return p is not None and p.kind == "assignment_expression" and p.kids and p.kids[0] is n


def assign_op(a):
    """Operator text of an assignment_expression node."""
    if len(a.kids) < 2:
        return None
    return a.t.text[a.kids[0].e:a.kids[-1].s].strip()


def fresh(T, base):
    used = set(re.findall(r"[A-Za-z_]\w*", T.text))
    if base not in used:
        return base
    i = 2
    while f"{base}{i}" in used:
        i += 1
    return f"{base}{i}"


# ----------------------------------------------------------------------------- variants
class Variant:
    __slots__ = ("rule", "site", "edits", "note")

    def __init__(self, rule, site, edits, note=""):
        self.rule, self.site, self.edits, self.note = rule, site, sorted(edits, key=lambda x: (x[0], x[1])), note


def apply_edits(text, edits):
    edits = sorted(enumerate(edits), key=lambda x: (x[1][0], x[1][1], x[0]))
    out, pos = [], 0
    for _, (s, e, r) in edits:
        if s < pos:
            return None
        out.append(text[pos:s])
        out.append(r)
        pos = e
    out.append(text[pos:])
    return "".join(out)


def overlap(e1, e2):
    for a in e1:
        for b in e2:
            if a[0] < b[1] and b[0] < a[1]:
                return True
            if a[0] == b[0] and not (a[0] == a[1] and b[0] == b[1]):
                return True
    return False


# ----------------------------------------------------------------------------- condition negation
def split_top(expr, ops):
    """Split expr at the top-level (paren depth 0) occurrences of one of ops; returns (op, parts) or None."""
    depth, i, n = 0, 0, len(expr)
    for op in ops:
        parts, last, depth, i = [], 0, 0, 0
        while i < n:
            c = expr[i]
            if c in "([{":
                depth += 1
            elif c in ")]}":
                depth -= 1
            elif depth == 0 and expr.startswith(op, i):
                if op in ("<", ">") and (expr[i + 1:i + 2] in ("<", ">", "=") or expr[i - 1:i] in ("<", ">", "-")):
                    i += 1
                    continue
                if op in ("==", "!=", "<=", ">=") and expr[i - 1:i] in ("<", ">") and op in ("<=", ">="):
                    i += 1
                    continue
                parts.append(expr[last:i])
                last = i + len(op)
                i += len(op)
                continue
            i += 1
        if parts:
            parts.append(expr[last:])
            return op, [p.strip() for p in parts]
    return None


def negate(c):
    c = c.strip()
    r = split_top(c, ["||"])
    if r:
        return " && ".join(wrap_neg(p, "&&") for p in r[1])
    r = split_top(c, ["&&"])
    if r:
        return " || ".join(wrap_neg(p, "||") for p in r[1])
    for op, nop in (("==", "!="), ("!=", "=="), ("<=", ">"), (">=", "<"), ("<", ">="), (">", "<=")):
        r = split_top(c, [op])
        if r and len(r[1]) == 2 and not re.search(r"[?=]", re.sub(r"[=!<>]=|\([^()]*\)", "", r[1][0] + r[1][1])):
            return f"{r[1][0]} {nop} {r[1][1]}"
    if c.startswith("!") and re.match(r"^!\s*([A-Za-z_][\w\.\->\[\]]*|\(.*\))$", c, re.S) and balanced(c[1:].strip()):
        inner = c[1:].strip()
        return inner[1:-1].strip() if inner.startswith("(") and inner.endswith(")") and balanced(inner[1:-1]) else inner
    if re.match(r"^[A-Za-z_][\w\.\->]*(\[[^\]]*\])*$", c) or (re.match(r"^[A-Za-z_]\w*\(.*\)$", c, re.S) and balanced(c)):
        return "!" + c
    return f"!({c})"


def balanced(s):
    d = 0
    for ch in s:
        if ch == "(":
            d += 1
        elif ch == ")":
            d -= 1
            if d < 0:
                return False
    return d == 0


def wrap_neg(p, outer):
    n = negate(p)
    if outer == "&&" and split_top(n, ["||"]):
        return f"({n})"
    return n


def cond_text(ifn):
    """Condition text (without the outer parentheses) of an if/while node."""
    c = next((k for k in ifn.kids if k.kind == "parenthesized_expression"), None)
    return (c, c.text[1:-1].strip()) if c else (None, None)


# ----------------------------------------------------------------------------- procedural rules
P_RULES = {}


def prule(name, symptoms, source, cls="natural", default=True):
    def deco(fn):
        P_RULES[name] = dict(fn=fn, symptoms=symptoms.split(), source=source, cls=cls, default=default)
        return fn
    return deco


def site(T, n):
    return f"L{T.lineno(n.s)}"


@prule("decl-order.move", "stack frame",
       "cookbook 'Declaration order of locals fixes stack-slot assignment'; notes actor_selectLod, trail_throwSparks")
def p_decl_move(T, ctx):
    for blk in T.by["compound_statement"]:
        ds = [k for k in blk.kids if k.kind == "declaration"]
        spans = [T.line_span(d.s, d.e) for d in ds]
        if len(ds) < 2 or not all(sp[2] for sp in spans):
            continue
        n = len(ds)
        for i in range(n):
            for j in range(n + 1):
                if j in (i, i + 1):
                    continue
                if n > 14 and abs(j - i) > 4 and j not in (0, n):
                    continue
                ls, le, _ = spans[i]
                at = spans[j][0] if j < n else spans[n - 1][1]
                yield Variant("decl-order.move", f"{site(T, ds[i])}->{j}", [(ls, le, ""), (at, at, T.text[ls:le])],
                              f"move `{ds[i].text}` to position {j} of its block")


def _innermost_block(T, nodes, floor):
    """Innermost compound statement (below floor) that holds every node of nodes."""
    best = floor
    cur = nodes[0].anc("compound_statement")
    chain = []
    while cur is not None:
        chain.append(cur)
        cur = cur.anc("compound_statement")
    for b in chain:
        if all(b.s <= n.s and n.e <= b.e for n in nodes):
            return b
    return best


@prule("decl-scope.sink", "stack frame reorder regalloc",
       "cookbook 'Sink everything first: move every function-level local into the innermost block that holds all its uses'")
def p_decl_sink(T, ctx):
    ds = decls(T)
    un = unique_names(T, ds)
    for d in un.values():
        if d.init:
            continue
        us = uses(T, d)
        if not us:
            continue
        inner = _innermost_block(T, us, d.block)
        if inner is d.block or not (d.block.s <= inner.s and inner.e <= d.block.e):
            continue
        ls, le, clean = T.line_span(d.node.s, d.node.e)
        if not clean:
            continue
        targets = [inner]
        up = inner.anc("compound_statement")
        if up is not None and up is not d.block:
            targets.append(up)
        for tb in targets:
            first = tb.kids[0] if tb.kids else None
            if first is None:
                continue
            bdecls = [k for k in tb.kids if k.kind == "declaration"]
            ind = T.indent(first.s)
            line = ind + d.node.text + "\n"
            fls = T.line_span(first.s, first.e)[0]
            if T.text[tb.s:first.s].count("\n") == 0:
                continue
            places = [("first", fls)]
            if bdecls:
                places.append(("last", T.line_span(bdecls[-1].s, bdecls[-1].e)[1]))
            for tag, at in places:
                yield Variant("decl-scope.sink", f"{site(T, d.node)}->L{T.lineno(tb.s)}.{tag}", [(ls, le, ""), (at, at, line)],
                              f"declare `{d.node.text}` in the block at line {T.lineno(tb.s)} ({tag})")


@prule("decl-scope.hoist", "stack frame reorder regalloc",
       "cookbook 'Block scopes and stack slots (-g3)': the inverse of sinking, for a local that the block scopes too tightly")
def p_decl_hoist(T, ctx):
    ds = decls(T)
    for d in ds:
        if d.block is T.body or d.init:
            continue
        ls, le, clean = T.line_span(d.node.s, d.node.e)
        if not clean:
            continue
        targets = []
        up = d.block.anc("compound_statement")
        if up is not None:
            targets.append(up)
        if T.body is not None and T.body not in targets:
            targets.append(T.body)
        for tb in targets:
            bdecls = [k for k in tb.kids if k.kind == "declaration"]
            first = tb.kids[0] if tb.kids else None
            if first is None:
                continue
            ind = T.indent(first.s)
            line = ind + d.node.text + "\n"
            places = [("first", T.line_span(first.s, first.e)[0])]
            if bdecls:
                places.append(("last", T.line_span(bdecls[-1].s, bdecls[-1].e)[1]))
            for tag, at in places:
                if ls <= at < le:
                    continue
                yield Variant("decl-scope.hoist", f"{site(T, d.node)}->L{T.lineno(tb.s)}.{tag}", [(ls, le, ""), (at, at, line)],
                              f"declare `{d.node.text}` in the block at line {T.lineno(tb.s)} ({tag})")


@prule("decl-init.split", "regalloc reorder stack",
       "cookbook 'IDO colors by the order locals are first assigned'; notes camera_updatePitch (f32 height = 0.0f at its declaration)")
def p_init_split(T, ctx):
    for d in decls(T):
        if not d.init or d.arr or d.init.strip().startswith("{"):
            continue
        blk = d.block
        stmts = [k for k in blk.kids if k.kind != "declaration"]
        if not stmts:
            continue
        ls, le, clean = T.line_span(d.node.s, d.node.e)
        if not clean:
            continue
        ind = T.indent(d.node.s)
        at = T.line_span(stmts[0].s, stmts[0].e)[0]
        newdecl = f"{ind}{d.type} {d.ptr}{d.name};\n"
        yield Variant("decl-init.split", site(T, d.node), [(ls, le, newdecl), (at, at, f"{ind}{d.name} = {d.init};\n")],
                      f"`{d.node.text}` -> declaration + first statement")


@prule("decl-init.merge", "regalloc reorder stack",
       "cookbook 'IDO colors by the order locals are first assigned'; notes camera_updatePitch")
def p_init_merge(T, ctx):
    ds = decls(T)
    un = unique_names(T, ds)
    for blk in T.by["compound_statement"]:
        stmts = [k for k in blk.kids if k.kind != "declaration"]
        for st in stmts[:4]:
            if st.kind != "expression_statement" or not st.kids or st.kids[0].kind != "assignment_expression":
                break
            a = st.kids[0]
            if assign_op(a) != "=" or a.kids[0].kind != "identifier":
                break
            d = un.get(a.kids[0].text)
            rhs = a.kids[-1]
            if d is None or d.block is not blk or d.init or d.arr:
                continue
            if any(n.kind in ("call_expression", "assignment_expression", "update_expression") for n in T.nodes if rhs.s <= n.s and n.e <= rhs.e):
                continue
            # the initializer may only read parameters, globals and literals: not other locals
            if any(n.text in un for n in T.by["identifier"] if rhs.s <= n.s and n.e <= rhs.e):
                continue
            ls, le, clean = T.line_span(st.s, st.e)
            dls, dle, dclean = T.line_span(d.node.s, d.node.e)
            if not (clean and dclean):
                continue
            ind = T.indent(d.node.s)
            yield Variant("decl-init.merge", site(T, st), [(dls, dle, f"{ind}{d.type} {d.ptr}{d.name} = {rhs.text};\n"), (ls, le, "")],
                          f"`{st.text}` -> initializer of the declaration")


def _runs(T):
    """Runs of consecutive expression statements in a block."""
    for blk in T.by["compound_statement"] + T.by["case_statement"]:
        run = []
        for k in blk.kids:
            if k.kind == "expression_statement" and T.line_span(k.s, k.e)[2]:
                run.append(k)
            else:
                if len(run) > 1:
                    yield run
                run = []
        if len(run) > 1:
            yield run


@prule("stmt-order.swap", "reorder regalloc insdel",
       "cookbook 'Source-assignment order colors v0/v1'; notes trail_createStreamEmitter, func_debug_1503F9E8, mp_initRacers")
def p_stmt_swap(T, ctx):
    for run in _runs(T):
        for i in range(len(run) - 1):
            a, b = run[i], run[i + 1]
            als, ale, _ = T.line_span(a.s, a.e)
            bls, ble, _ = T.line_span(b.s, b.e)
            yield Variant("stmt-order.swap", site(T, a), [(als, ale, ""), (ble, ble, T.text[als:ale])],
                          f"swap `{a.text[:40]}` and `{b.text[:40]}`")


@prule("stmt-order.move", "reorder regalloc insdel",
       "cookbook 'Source-assignment order colors v0/v1'; notes func_debug_1503F9E8 (assign next first, then tag, then size)")
def p_stmt_move(T, ctx):
    for run in _runs(T):
        n = len(run)
        spans = [T.line_span(s.s, s.e) for s in run]
        for i in range(n):
            for j in range(n + 1):
                if j in (i, i + 1) or abs(j - i) > 4 or (j == i + 2) or (j == i - 1):
                    continue  # adjacent swaps are stmt-order.swap
                ls, le, _ = spans[i]
                at = spans[j][0] if j < n else spans[n - 1][1]
                yield Variant("stmt-order.move", f"{site(T, run[i])}->{j - i:+d}", [(ls, le, ""), (at, at, T.text[ls:le])],
                              f"move `{run[i].text[:40]}` by {j - i:+d} statements")


@prule("stmt-order.across", "reorder regalloc insdel",
       "notes collision_allocMapTriTables (count read before the assert), mp_initRacers; cookbook 'Source-assignment order colors v0/v1'")
def p_stmt_across(T, ctx):
    for blk in T.by["compound_statement"]:
        kids = blk.kids
        for i, k in enumerate(kids):
            if k.kind != "expression_statement" or not k.kids or k.kids[0].kind != "assignment_expression":
                continue
            ls, le, clean = T.line_span(k.s, k.e)
            if not clean:
                continue
            if i > 0 and kids[i - 1].kind in ("if_statement", "for_statement", "while_statement", "do_statement", "switch_statement"):
                pls, ple, pclean = T.line_span(kids[i - 1].s, kids[i - 1].e)
                if pclean:
                    yield Variant("stmt-order.across", site(T, k) + ".up", [(ls, le, ""), (pls, pls, T.text[ls:le])],
                                  f"move `{k.text[:40]}` above the {kids[i - 1].kind.split('_')[0]} before it")
            if i + 1 < len(kids) and kids[i + 1].kind in ("if_statement", "for_statement", "while_statement", "do_statement", "switch_statement"):
                nls, nle, nclean = T.line_span(kids[i + 1].s, kids[i + 1].e)
                if nclean:
                    yield Variant("stmt-order.across", site(T, k) + ".down", [(ls, le, ""), (nle, nle, T.text[ls:le])],
                                  f"move `{k.text[:40]}` below the {kids[i + 1].kind.split('_')[0]} after it")


@prule("name-value.reuse", "regalloc insdel reorder",
       "notes collision_allocMapTriTables (the count local read before the assert and used there); cookbook 'Same-typed reads CSE into one load'")
def p_reuse_value(T, ctx):
    ds = decls(T)
    un = unique_names(T, ds)
    for st in T.by["expression_statement"]:
        if not st.kids or st.kids[0].kind != "assignment_expression" or st.parent is None or st.parent.kind != "compound_statement":
            continue
        a = st.kids[0]
        if assign_op(a) != "=" or a.kids[0].kind != "identifier" or a.kids[0].text not in un:
            continue
        x = a.kids[0].text
        rhs = a.kids[-1]
        key = re.sub(r"\s+", " ", rhs.text)
        if rhs.kind in ("number_literal", "char_literal", "string_literal") or len(key) < 3:
            continue
        if any(k.kind in ("call_expression", "assignment_expression", "update_expression") for k in T.nodes if rhs.s <= k.s and k.e <= rhs.e):
            continue
        blk = st.parent
        ls, le, clean = T.line_span(st.s, st.e)
        if not clean:
            continue
        occ = [n for n in T.nodes if n.kind == rhs.kind and re.sub(r"\s+", " ", n.text) == key and not (st.s <= n.s and n.e <= st.e)
               and blk.s <= n.s and n.e <= blk.e and _rvalue_use(n)]
        xs = [n for n in T.idents(x)]
        after = [n for n in occ if n.s > st.e]
        nxt = [n.s for n in xs if n.s > st.e and is_lhs(n)]
        if nxt:
            after = [n for n in after if n.s < min(nxt)]
        before = [n for n in occ if n.e < st.s]
        if after:
            yield Variant("name-value.reuse", site(T, st) + ".after", [(n.s, n.e, x) for n in after],
                          f"later reads of `{key}` use the local `{x}` ({len(after)} sites)")
        if before:
            first = T.stmt_anc(before[0])
            if first is None or first.parent is not blk:
                continue
            if any(first.s <= n.s < st.s for n in xs):
                continue
            fls = T.line_span(first.s, first.e)[0]
            edits = [(ls, le, ""), (fls, fls, T.text[ls:le])] + [(n.s, n.e, x) for n in before]
            yield Variant("name-value.reuse", site(T, st) + ".before", edits,
                          f"`{st.text}` moves up to line {T.lineno(first.s)}; {len(before)} earlier reads of `{key}` use `{x}`")
            if after:
                yield Variant("name-value.reuse", site(T, st) + ".both", edits + [(n.s, n.e, x) for n in after],
                              f"`{st.text}` moves up to line {T.lineno(first.s)}; every read of `{key}` uses `{x}`")


SIDE = ("call_expression", "assignment_expression", "update_expression")


def _rvalue_use(n):
    p = n.parent
    if p is None:
        return False
    if is_lhs(n):
        return False
    if p.kind == "update_expression":
        return False
    if p.kind == "pointer_expression" and p.text.startswith("&"):
        return False
    if p.kind == "call_expression" and p.kids and p.kids[0] is n:
        return False
    if p.kind in ("field_expression", "subscript_expression") and p.kids and p.kids[0] is n and is_lhs(p):
        # a base of an lvalue is still an rvalue use of the base pointer
        return n.kind != "identifier"
    if p.kind == "sizeof_expression":
        return False
    return True


def _name_for(expr_node):
    tx = expr_node.text
    if expr_node.kind == "field_expression":
        m = re.search(r"(\w+)\s*$", tx)
        return m.group(1) if m else "val"
    if expr_node.kind == "call_expression":
        m = re.match(r"\w*?_?(?:get|find|new|alloc|create)([A-Z]\w*)\s*\(", tx)
        if m:
            return m.group(1)[0].lower() + m.group(1)[1:]
        return "ret"
    if expr_node.kind == "subscript_expression":
        m = re.match(r"g?([A-Za-z]\w*?)s?\[", tx)
        return (m.group(1)[0].lower() + m.group(1)[1:]) if m else "elem"
    if expr_node.kind == "pointer_expression":
        m = re.match(r"&\s*g?([A-Za-z]\w*?)s?\[", tx)
        return (m.group(1)[0].lower() + m.group(1)[1:]) if m else "ptr"
    if expr_node.kind == "binary_expression":
        p = expr_node.parent
        return "index" if p is not None and p.kind == "subscript_expression" else "value"
    return "val"


GCC_MAP = {"long int": "s32", "int": "s32", "long unsigned int": "u32", "unsigned int": "u32", "short int": "s16",
           "short unsigned int": "u16", "float": "f32", "double": "f64", "unsigned char": "u8", "signed char": "s8",
           "char": "char"}


def probe_types(ctx, T, cands):
    """Types of candidate expressions, read from gcc's diagnostics (container gcc, syntax only).

    cands: list of (expr_text, stmt_start).  Returns {index: type string}.
    """
    text = T.text
    inserts = []
    for i, (expr, pos) in enumerate(cands):
        ls = text.rfind("\n", 0, pos) + 1
        inserts.append((ls, i, f"{{ __typeof__({expr}) *__ip_{i} = (struct __idiom_probe *)0; }}\n"))
    inserts.sort()
    out, pos = [], 0
    for ls, i, line in inserts:
        out.append(text[pos:ls])
        out.append(line)
        pos = ls
    out.append(text[pos:])
    probe = ctx["prefix"] + "".join(out) + "\n"
    pf = ctx["out"] / "probe.c"
    pf.write_text(probe, encoding="latin-1")
    o = ctx["crun"]("LC_ALL=C gcc -fsyntax-only -std=gnu89 -fno-diagnostics-show-caret -fmax-errors=0 probe.c 2>&1 "
                    "| grep -E '__idiom_probe|__ip_' ; true", ctx["out"])
    lines = probe.split("\n")
    types = {}
    for m in re.finditer(r"probe\.c:(\d+):\d+: warning: initialization of '([^']+)' (?:\{aka '[^']+'\} )?from incompatible pointer type 'struct __idiom_probe \*'", o):
        src = lines[int(m.group(1)) - 1]
        mi = re.search(r"\*__ip_(\d+) =", src)
        if not mi:
            continue
        ty = m.group(2).strip()
        if not ty.endswith("*") or "(" in ty or "[" in ty or "<" in ty or "{" in ty:
            continue
        ty = ty[:-1].strip()
        ty = GCC_MAP.get(ty, ty)
        if not ty.endswith("*"):
            ty = re.sub(r"^const\s+", "", ty)
            ty = GCC_MAP.get(ty, ty)
        if ty == "void":
            continue
        types[int(mi.group(1))] = ty
    return types


def _name_candidates(T):
    """Expressions worth a named local: repeated field/element loads, calls in conditions, loads passed as arguments."""
    groups = collections.OrderedDict()
    for n in T.nodes:
        if n.kind not in ("field_expression", "subscript_expression", "call_expression", "pointer_expression", "binary_expression"):
            continue
        if n.kind == "pointer_expression" and not (n.text.startswith("&") and "[" in n.text):
            continue
        if n.kind == "binary_expression":
            p = n.parent
            if p is None or len(n.kids) != 2:
                continue
            as_index = p.kind == "subscript_expression" and p.kids[0] is not n
            lit = lambda k: k.kind == "number_literal"
            as_arg = p.kind == "argument_list" and not lit(n.kids[0]) and not lit(n.kids[1])
            if not (as_index or as_arg):
                continue
        if not _rvalue_use(n):
            continue
        if n.anc("declaration") is not None:
            continue
        key = re.sub(r"\s+", " ", n.text)
        groups.setdefault(key, []).append(n)
    out = []
    for key, ns in groups.items():
        first = ns[0]
        st = T.stmt_anc(first)
        if st is None or st.kind in ("for_statement", "while_statement", "do_statement", "declaration", "case_statement", "switch_statement"):
            continue
        has_side = any(k.kind in SIDE for k in T.nodes if first.s <= k.s and k.e <= first.e and k is not first) or first.kind == "call_expression"
        if has_side and first.kind != "call_expression":
            continue
        p = first.parent
        single_ok = False
        if first.kind == "call_expression":
            # only a call whose result is tested or passed on (not a statement, not already assigned)
            if p.kind in ("expression_statement",) or (p.kind == "assignment_expression" and p.kids[-1] is first):
                continue
            single_ok = True
            ns = [first]
        elif first.kind == "binary_expression":
            single_ok = True
        else:
            if p.kind == "argument_list" or (p.kind in ("field_expression", "subscript_expression") and p.kids[0] is first):
                single_ok = True
        if len(ns) >= 2 or single_ok:
            prio = 0 if len(ns) >= 2 else 1 if first.kind == "binary_expression" else 2 if first.kind == "call_expression" else 3
            out.append((prio, len(out), key, ns, st))
    out.sort()
    return [(key, ns, st) for _, _, key, ns, st in out]


@prule("name-value.local", "frame stack regalloc insdel",
       "cookbook 'Binding a field-loaded pointer to a NAMED local lands it in v0', 'Hoist a p = &arg->sub pointer once'; "
       "reviews 159/167 (a used local for the status / the queue pointer gives the missing stack word)")
def p_name_value(T, ctx):
    cands = _name_candidates(T)[:100]
    if not cands or not ctx.get("crun"):
        return  # the types of the new locals come from the container's gcc
    types = probe_types(ctx, T, [(ns[0].text, st.s) for _, ns, st in cands])
    fdecls = [k for k in T.body.kids if k.kind == "declaration"]
    first_stmt = next((k for k in T.body.kids if k.kind != "declaration"), None)
    if first_stmt is None:
        return
    for i, (key, ns, st) in enumerate(cands):
        ty = types.get(i)
        if not ty:
            continue
        first = ns[0]
        name = fresh(T, _name_for(first))
        blk = st.parent if st.parent.kind == "compound_statement" else st.parent.anc("compound_statement")
        ind_b = T.indent(T.body.kids[0].s) if T.body.kids else "    "
        decl_line = f"{ind_b}{ty}{'' if ty.endswith('*') else ' '}{name};\n"
        places = []
        if fdecls:
            places.append(("last", T.line_span(fdecls[-1].s, fdecls[-1].e)[1]))
            places.append(("first", T.line_span(fdecls[0].s, fdecls[0].e)[0]))
        else:
            places.append(("last", T.line_span(first_stmt.s, first_stmt.e)[0]))
        sls = T.line_span(st.s, st.e)[0]
        ind_s = T.indent(st.s)
        assign = f"{ind_s}{name} = {first.text};\n"
        if blk is not None and blk is not T.body and blk.kids and T.text[blk.s:blk.kids[0].s].count("\n"):
            # a local of the block that uses it (cookbook: block scopes and stack slots)
            bd = [k for k in blk.kids if k.kind == "declaration"]
            bline = f"{T.indent(blk.kids[0].s)}{ty}{'' if ty.endswith('*') else ' '}{name};\n"
            bat = T.line_span(bd[-1].s, bd[-1].e)[1] if bd else T.line_span(blk.kids[0].s, blk.kids[0].e)[0]
            places.append(("block", (bat, bline)))
        sets = [("all", [n for n in ns if blk.s <= n.s and n.e <= blk.e])] if len(ns) > 1 else []
        sets.append(("one", [first]))
        for stag, occ in sets:
            rep = [(n.s, n.e, name) for n in occ]
            for ptag, at in places:
                dl = decl_line
                if ptag == "block":
                    at, dl = at
                if at == sls:
                    edits = [(at, at, dl + assign)] + rep
                else:
                    edits = [(at, at, dl), (sls, sls, assign)] + rep
                yield Variant("name-value.local", f"{site(T, first)}:{key[:30]}.{stag}.{ptag}", edits,
                              f"`{ty} {name} = {key}` before line {T.lineno(st.s)} ({stag} uses, declared {ptag})")


@prule("inline-local.all", "frame stack regalloc insdel",
       "cookbook 'A pointer written through reloads: store straight through p->field, do not cache the pointer'; "
       "notes prop_grabAndSwingCharacter (target->mv->grabState, no control local)")
def p_inline_local(T, ctx):
    ds = decls(T)
    un = unique_names(T, ds)
    for d in un.values():
        if d.arr:
            continue
        us = uses(T, d)
        if not us or len(us) > 12:
            continue
        defs = [n for n in us if is_lhs(n)]
        if any(n.parent.kind in ("update_expression",) or (n.parent.kind == "pointer_expression" and n.parent.text.startswith("&")) for n in us):
            continue
        rhs = None
        edits = []
        dls, dle, dclean = T.line_span(d.node.s, d.node.e)
        if not dclean:
            continue
        if d.init and not defs:
            rhs_text = d.init
            edits.append((dls, dle, ""))
            rd = us
        elif len(defs) == 1 and not d.init:
            a = defs[0].parent
            if assign_op(a) != "=":
                continue
            rhs = a.kids[-1]
            rhs_text = rhs.text
            rd = [n for n in us if n is not defs[0]]
            if any(n.s < a.s for n in rd):
                continue
            if a.parent.kind == "expression_statement":
                ls, le, clean = T.line_span(a.parent.s, a.parent.e)
                if not clean:
                    continue
                edits += [(dls, dle, ""), (ls, le, "")]
            elif a.parent.kind == "parenthesized_expression":
                # (x = e) inside a condition
                edits += [(dls, dle, ""), (a.parent.s, a.parent.e, _paren(rhs_text))]
            else:
                continue
        else:
            continue
        if re.search(r"\w\s*\(|\+\+|--|[^=!<>]=[^=]", rhs_text):
            continue  # calls and side effects are not duplicated
        if not rd:
            continue
        for n in rd:
            rep = _paren(rhs_text)
            ma = re.match(r"^\(&(.+\])\)$", rep)
            if ma and T.text[n.e:n.e + 2] == "->":
                edits.append((n.s, n.e + 2, ma.group(1) + "."))  # (&a[i])->f is a[i].f
            else:
                edits.append((n.s, n.e, rep))
        yield Variant("inline-local.all", site(T, d.node), edits, f"use `{rhs_text}` in place of the local `{d.name}`")


@prule("inline-local.region", "frame stack regalloc insdel",
       "notes prop_grabAndSwingCharacter (target->mv->grabState throughout that branch, no control local there); "
       "cookbook 'don't cache the pointer once when the asm re-loads it'")
def p_inline_region(T, ctx):
    ds = decls(T)
    un = unique_names(T, ds)
    for d in un.values():
        if d.arr:
            continue
        us = uses(T, d)
        defs = [n for n in us if is_lhs(n) and assign_op(n.parent) == "="]
        if len(defs) < 2 and not d.init:
            continue  # a single definition is inline-local.all
        if any(n.parent.kind == "pointer_expression" and n.parent.text.startswith("&") for n in us):
            continue
        for df in defs:
            a = df.parent
            rhs_text = a.kids[-1].text
            if re.search(r"\w\s*\(|\+\+|--|[^=!<>]=[^=]", rhs_text) or re.search(r"\b%s\b" % re.escape(d.name), rhs_text):
                continue
            if a.parent.kind == "expression_statement":
                st = a.parent
                blk = st.parent
                ls, le, clean = T.line_span(st.s, st.e)
                if not clean:
                    continue
                lo, hi = st.e, blk.e
                edits = [(ls, le, "")]
            elif a.parent.kind == "parenthesized_expression":
                ifn = a.anc("if_statement")
                if ifn is None or len(ifn.kids) < 2 or not (ifn.kids[0].s <= a.s and a.e <= ifn.kids[0].e):
                    continue
                lo, hi = a.e, ifn.kids[1].e
                edits = [(a.parent.s, a.parent.e, _paren(rhs_text))]
            else:
                continue
            nxt = [n.s for n in defs if lo <= n.s < hi]
            if nxt:
                hi = min(nxt)
            rd = [n for n in us if lo <= n.s < hi and not is_lhs(n)]
            if not rd or any(n.parent.kind == "update_expression" for n in rd):
                continue
            for n in rd:
                edits.append((n.s, n.e, _paren(rhs_text)))
            yield Variant("inline-local.region", site(T, df), edits,
                          f"from line {T.lineno(df.s)}: use `{rhs_text}` in place of `{d.name}` ({len(rd)} uses), no assignment")


@prule("decl-scope.sink-all", "stack frame reorder regalloc",
       "cookbook 'Sink everything first ... That alone matched several files'")
def p_sink_all(T, ctx):
    ds = decls(T)
    un = unique_names(T, ds)
    moves = []
    for d in un.values():
        if d.init or d.block is not T.body:
            continue
        us = uses(T, d)
        if not us:
            continue
        inner = _innermost_block(T, us, d.block)
        if inner is d.block or not inner.kids or T.text[inner.s:inner.kids[0].s].count("\n") == 0:
            continue
        ls, le, clean = T.line_span(d.node.s, d.node.e)
        if clean:
            moves.append((d, inner, ls, le))
    if len(moves) < 2:
        return
    for tag in ("first", "last"):
        edits, ins = [], collections.defaultdict(str)
        for d, inner, ls, le in moves:
            edits.append((ls, le, ""))
            bdecls = [k for k in inner.kids if k.kind == "declaration"]
            first = inner.kids[0]
            at = T.line_span(first.s, first.e)[0] if (tag == "first" or not bdecls) else T.line_span(bdecls[-1].s, bdecls[-1].e)[1]
            ins[at] += T.indent(first.s) + d.node.text + "\n"
        edits += [(at, at, txt) for at, txt in ins.items()]
        yield Variant("decl-scope.sink-all", tag, edits, f"sink {len(moves)} function-level locals into their blocks ({tag})")


def _paren(e):
    e = e.strip()
    if re.match(r"^[A-Za-z_]\w*((\.|->)\w+|\[[^\]]*\])*$", e) or (e.startswith("(") and e.endswith(")") and balanced(e[1:-1])):
        return e
    return f"({e})"


RETYPE = {"s32": ["u32"], "u32": ["s32"], "s16": ["u16", "s32"], "u16": ["s16", "s32"], "s8": ["u8", "s32"],
          "u8": ["s8", "s32"], "int": ["u32"], "unsigned int": ["s32"]}


@prule("local-type.width-sign", "insdel regalloc branch",
       "MATCHING.md 'Local widths: widening a u8 temporary to s32 can fix allocation'; notes actor_swapSlots (u32 idxA, s32 idxB), "
       "debugger_drawRegisters (unsigned compares)")
def p_retype(T, ctx):
    for d in decls(T):
        if d.ptr or d.arr or d.type not in RETYPE:
            continue
        m = re.match(re.escape(d.type), d.node.text)
        if not m:
            continue
        for nt in RETYPE[d.type]:
            yield Variant("local-type.width-sign", f"{site(T, d.node)}:{d.name}:{nt}", [(d.node.s, d.node.s + len(d.type), nt)],
                          f"`{d.name}`: {d.type} -> {nt}")


def _int_literal(text):
    """The value of an integer literal (decimal, hex or octal, with a u/l suffix), else None."""
    m = re.match(r"^(-?)\s*(0[xX][0-9a-fA-F]+|\d+)[uUlL]*$", text.strip())
    return (-1 if m.group(1) else 1) * int(m.group(2), 0) if m else None


def _unparen(n):
    """The node that holds n, above any parentheses around it."""
    p = n.parent
    while p is not None and p.kind == "parenthesized_expression":
        p = p.parent
    return p


def _binop(n):
    """(operator, other operand) of a binary expression whose operand is n."""
    p = _unparen(n)
    if p is None or p.kind != "binary_expression" or len(p.kids) != 2:
        return None, None
    other = p.kids[1] if p.kids[0].s <= n.s < p.kids[0].e else p.kids[0]
    return p.t.text[p.kids[0].e:p.kids[1].s].strip(), other


def _const_tests(T, d):
    """The constant tests of a local as keys: `x & K`, `(x & K) == C`, and `x == C` (or another compare) when C is
    not 0, 1 or -1 (almost every local is compared with those, so they would group locals that share nothing)."""
    keys = set()
    for n in uses(T, d):
        op, other = _binop(n)
        if op is None or other.kind != "number_literal" or _int_literal(other.text) is None:
            continue
        k = _int_literal(other.text)
        if op in ("&", "|", "^"):
            op2, other2 = _binop(_unparen(n))
            if op2 in ("==", "!=", "<", ">", "<=", ">=") and other2.kind == "number_literal" and _int_literal(other2.text) is not None:
                keys.add((op, k, op2, _int_literal(other2.text)))
            else:
                keys.add((op, k))
        elif op in ("==", "!=", "<", ">", "<=", ">=") and k not in (-1, 0, 1):
            keys.add((op, k))
    return keys


@prule("local-type.width-sign-group", "insdel regalloc branch",
       "notes collision_findFloorCore round 3 (FB2): two flag locals masked and compared with the same constant "
       "(`(a & 0x1F) == 8`, `(b & 0x1F) == 8`) both became u32; one alone changed nothing")
def p_retype_group(T, ctx):
    ds = decls(T)
    un = unique_names(T, ds)
    groups = collections.defaultdict(list)
    for d in un.values():
        if d.ptr or d.arr or d.type not in RETYPE or not d.node.text.startswith(d.type):
            continue
        for key in _const_tests(T, d):
            groups[(d.type, key)].append(d)
    done = set()
    for (ty, key), g in sorted(groups.items(), key=lambda x: x[1][0].node.s):
        names = frozenset(d.name for d in g)
        if not 2 <= len(g) <= 4 or names in done:
            continue
        done.add(names)
        for nt in RETYPE[ty]:
            yield Variant("local-type.width-sign-group", f"{site(T, g[0].node)}:{'+'.join(d.name for d in g)}:{nt}",
                          [(d.node.s, d.node.s + len(ty), nt) for d in g],
                          f"`{'`, `'.join(d.name for d in g)}` (each tested against the same constant): {ty} -> {nt}")


def _stmt_assigns(T, d):
    out = []
    for n in uses(T, d):
        if is_lhs(n) and assign_op(n.parent) == "=" and n.parent.parent is not None and n.parent.parent.kind == "expression_statement":
            out.append(n.parent.parent)
    return out


LOOPS = ("for_statement", "while_statement", "do_statement")


def _loop_shape(T, st):
    """(innermost loop that holds st, its shape): the loop head and the kinds of the body's statements, when st is a
    statement of the loop body."""
    k = st.anc(*LOOPS)
    if k is None:
        return None, None
    body = next((c for c in k.kids if c.kind == "compound_statement"), None)
    if body is None or st.parent is not body:
        return None, None
    norm = lambda s: re.sub(r"\s+", " ", s).strip()  # noqa: E731
    head = norm(T.text[k.s:body.s]) if k.kind != "do_statement" else norm(T.text[body.e:k.e])
    return k, (k.kind, head, tuple(c.kind for c in body.kids))


def _value_range(T, d, st, us, group=()):
    """The uses of local d that read the value that statement st assigns (st's own target included), or None when
    a plain text test cannot tell: the uses from st up to the next statement of st's block that assigns d, or the
    end of the block. After the block, the next use of d must be an assignment that always runs (a statement of a
    block that holds st, or another assignment of the group, which writes the same new local), and a loop round
    st must not read d before st."""
    def plain_def(n, holder):
        st2 = n.parent.parent if is_lhs(n) and assign_op(n.parent) == "=" else None
        return (st2 is not None and st2.kind == "expression_statement" and st2.parent is not None
                and st2.parent.s <= holder.s and holder.e <= st2.parent.e)
    defs = [n.s for n in us if n.s > st.e and plain_def(n, st) and n.parent.parent.parent is st.parent]
    end = min(defs + [st.parent.e])
    occ = [n for n in us if st.s <= n.s < end]
    after = [n for n in us if n.s >= end]
    if after and end == st.parent.e and not plain_def(after[0], st.parent) and after[0].parent.parent not in group:
        return None  # a read after the block, or an assignment that may not run: the value may reach a read
    k = st.anc(*LOOPS)
    while k is not None:
        before = [n for n in us if k.s <= n.s < st.s]
        if before and not (is_lhs(before[0]) and assign_op(before[0].parent) == "="):
            return None  # the loop reads d before st: the value may come round
        k = k.anc(*LOOPS)
    return occ


@prule("local-reuse.split-group", "frame stack regalloc",
       "notes collision_findFloorCore round 3 (FB2): the two ceiling loops assign the candidate height to their own "
       "local and the main loop keeps `height`; cookbook 'Split a reused variable to consume a pad'")
def p_split_group(T, ctx):
    if T.by["goto_statement"] or T.by["labeled_statement"]:
        return
    ds = decls(T)
    un = unique_names(T, ds)
    for d in un.values():
        if d.arr:
            continue
        us = uses(T, d)
        sts = [st for st in _stmt_assigns(T, d)
               if not any(n.text == d.name for n in T.by["identifier"] if st.kids[0].kids[-1].s <= n.s and n.e <= st.kids[0].kids[-1].e)]
        if len(sts) < 2:
            continue
        dls, dle, dclean = T.line_span(d.node.s, d.node.e)
        if not dclean:
            continue
        # groups: the assignments that store the same value, that set without one of them, and those in sibling loops
        # of one shape (whatever value they store)
        groups = []
        by_value, by_shape = collections.defaultdict(list), collections.defaultdict(list)
        for st in sts:
            by_value[re.sub(r"\s+", " ", st.kids[0].kids[-1].text)].append(st)
            k, shape = _loop_shape(T, st)
            if shape is not None:
                by_shape[shape].append((k, st))
        for g in by_value.values():
            if len(g) >= 2:
                groups.append(("value", g))
            if 3 <= len(g) <= 6:
                groups += [(f"value-L{T.lineno(x.s)}", [y for y in g if y is not x]) for x in g]
        for g in by_shape.values():
            loops = [k for k, _ in g]
            if len(g) >= 2 and not any(a is not b and a.s <= b.s and b.e <= a.e for a in loops for b in loops):
                groups.append(("loops", [st for _, st in g]))
        seen = set()
        spare = [x for x in ds if x is not d and (x.type, x.ptr) == (d.type, d.ptr) and not x.arr and not x.init
                 and not uses(T, x) and x.name in un]
        for gtag, g in groups:
            key = frozenset(st.s for st in g)
            if key in seen:
                continue
            seen.add(key)
            occ = {}
            for st in g:
                r = _value_range(T, d, st, us, g)
                if r is None:
                    break
                occ.update((n.s, n) for n in r)
            else:
                occ = list(occ.values())
                if len(occ) == len(us):
                    continue  # the old local keeps nothing: a rename, not a split
                names = [(fresh(T, d.name + "2"), True)]
                names += [(x.name, False) for x in spare if x.block.s <= min(st.s for st in g) and max(st.e for st in g) <= x.block.e][:2]
                for name, new in names:
                    edits = [(n.s, n.e, name) for n in occ]
                    if new:
                        edits.append((dle, dle, f"{T.indent(d.node.s)}{d.type} {d.ptr}{name};\n"))
                    yield Variant("local-reuse.split-group", f"{site(T, g[0])}:{d.name}.{gtag}.{name if not new else 'new'}", edits,
                                  f"{len(g)} assignments of `{d.name}` ({gtag}) and their reads use "
                                  + (f"the new local `{name}`" if new else f"the unused local `{name}`"))


@prule("local-reuse.split", "frame stack regalloc",
       "cookbook 'Split a reused variable to consume a pad, one split at a time'")
def p_split_local(T, ctx):
    ds = decls(T)
    un = unique_names(T, ds)
    for d in un.values():
        if d.arr:
            continue
        sts = _stmt_assigns(T, d)
        if len(sts) < 2:
            continue
        us = uses(T, d)
        dls, dle, dclean = T.line_span(d.node.s, d.node.e)
        if not dclean:
            continue
        for k in range(1, len(sts)):
            st = sts[k]
            a = st.kids[0]
            rhs = a.kids[-1]
            if any(n.text == d.name for n in T.by["identifier"] if rhs.s <= n.s and n.e <= rhs.e):
                continue  # an update of the old value, not a new value
            name = fresh(T, d.name + "2")
            ends = [("rest", len(T.text))]
            if k + 1 < len(sts):
                ends.append(("next", sts[k + 1].s))
            for etag, end in ends:
                occ = [n for n in us if st.s <= n.s < end]
                if not occ or len(occ) == len(us):
                    continue
                ind = T.indent(d.node.s)
                newdecl = f"{ind}{d.type} {d.ptr}{name};\n"
                for ptag, at in (("after", dle), ("before", dls)):
                    yield Variant("local-reuse.split", f"{site(T, st)}:{d.name}.{etag}.{ptag}",
                                  [(at, at, newdecl)] + [(n.s, n.e, name) for n in occ],
                                  f"second value of `{d.name}` (from line {T.lineno(st.s)}) gets its own local `{name}` ({etag}, declared {ptag})")


@prule("local-reuse.merge", "frame stack regalloc",
       "notes func_debug_16001728 (one u32 local holds the address and then the text row: no pad, no fake)")
def p_merge_locals(T, ctx):
    ds = [d for d in decls(T) if not d.arr and not d.init]
    un = unique_names(T, ds)
    lst = list(un.values())
    info = {}
    for d in lst:
        us = uses(T, d)
        if us:
            info[d.name] = (min(n.s for n in us), max(n.e for n in us), us)
    for a in lst:
        for b in lst:
            if a is b or a.name not in info or b.name not in info:
                continue
            if (a.type, a.ptr) != (b.type, b.ptr):
                continue
            if info[a.name][1] >= info[b.name][0]:
                continue  # b must start after a ends
            first_b = info[b.name][2][0]
            if not is_lhs(first_b):
                continue
            # keep = which declaration survives
            for keep, drop in ((a, b), (b, a)):
                ls, le, clean = T.line_span(drop.node.s, drop.node.e)
                if not clean:
                    continue
                edits = [(ls, le, "")] + [(n.s, n.e, keep.name) for n in info[drop.name][2]]
                yield Variant("local-reuse.merge", f"{site(T, a.node)}:{a.name}+{b.name}.keep-{keep.name}", edits,
                              f"`{a.name}` and `{b.name}` (disjoint lifetimes) share the local `{keep.name}`")


def _only_return(blk_or_stmt):
    tx = blk_or_stmt.text.strip()
    return bool(re.match(r"^\{\s*return\s*;\s*\}$|^return\s*;$", tx))


@prule("guard.to-nest", "branch insdel reorder",
       "cookbook 'Choose the 0/1-return shape by the asm branch form'; notes swarm_updatePercher (bc1fl to the epilogue vs bc1f to a merged end)",
       default=False)
def p_guard_nest(T, ctx):
    if T.body is None:
        return
    kids = T.body.kids
    for i, k in enumerate(kids):
        if k.kind != "if_statement" or any(c.kind == "else_clause" for c in k.kids):
            continue
        cnode, c = cond_text(k)
        if cnode is None or len(k.kids) < 2 or not _only_return(k.kids[1]):
            continue
        rest = kids[i + 1:]
        if not rest:
            continue
        if any(n.kind in ("declaration", "labeled_statement") for n in rest):
            continue
        ls, le, clean = T.line_span(k.s, k.e)
        if not clean:
            continue
        ind = T.indent(k.s)
        end_ls = T.line_span(T.body.e - 1, T.body.e)[0]
        yield Variant("guard.to-nest", site(T, k), [(ls, le, f"{ind}if ({negate(c)}) {{\n"), (end_ls, end_ls, f"{ind}}}\n")],
                      f"`if ({c}) return;` -> `if ({negate(c)}) {{ ...rest... }}`")


@prule("guard.to-early-return", "branch insdel reorder",
       "cookbook 'Choose the 0/1-return shape by the asm branch form'; notes effect_spawnHitSplash (if/else in place of the early return)")
def p_guard_early(T, ctx):
    if T.body is None or not T.body.kids:
        return
    if not re.match(r"\s*void\b", T.text):
        return
    k = T.body.kids[-1]
    if k.kind != "if_statement" or any(c.kind == "else_clause" for c in k.kids) or len(k.kids) < 2:
        return
    cnode, c = cond_text(k)
    body = k.kids[1]
    if cnode is None or body.kind != "compound_statement" or any(x.kind == "declaration" for x in body.kids):
        return
    ls, le, clean = T.line_span(k.s, k.e)
    hls, hle, _ = T.line_span(k.s, body.s + 1)
    if not clean or T.text[body.s + 1:hle].strip():
        return
    ind = T.indent(k.s)
    tls = T.line_span(body.e - 1, body.e)[0]
    yield Variant("guard.to-early-return", site(T, k),
                  [(hls, hle, f"{ind}if ({negate(c)}) {{\n{ind}    return;\n{ind}}}\n"), (tls, le, "")],
                  f"last `if ({c}) {{...}}` -> `if ({negate(c)}) return;` + body")


@prule("if-else.invert", "branch insdel reorder",
       "cookbook 'An empty if-body with a populated else ... use it (don't invert) when the asm branches that way': here the natural inverse, "
       "swapping the arms under the negated test")
def p_if_invert(T, ctx):
    for k in T.by["if_statement"]:
        el = next((c for c in k.kids if c.kind == "else_clause"), None)
        if el is None or len(k.kids) < 3:
            continue
        cons = k.kids[1]
        alt = el.kids[0] if el.kids else None
        if alt is None or alt.kind != "compound_statement" or cons.kind != "compound_statement":
            continue
        if k.parent is not None and k.parent.kind == "else_clause":
            continue
        cnode, c = cond_text(k)
        if cnode is None:
            continue
        new = f"if ({negate(c)}) {alt.text} else {cons.text}"
        yield Variant("if-else.invert", site(T, k), [(k.s, k.e, new)], f"swap the arms of `if ({c[:40]})`")


@prule("chain-assign.merge", "reorder regalloc insdel",
       "notes collision_allocMapTriTables (US: a = b = value); save_initMenu")
def p_chain_merge(T, ctx):
    for run in _runs(T):
        for i in range(len(run) - 1):
            a, b = run[i], run[i + 1]
            if not (a.kids and b.kids and a.kids[0].kind == "assignment_expression" and b.kids[0].kind == "assignment_expression"):
                continue
            aa, bb = a.kids[0], b.kids[0]
            if assign_op(aa) != "=" or assign_op(bb) != "=":
                continue
            if aa.kids[-1].text != bb.kids[-1].text or aa.kids[-1].kind not in ("number_literal", "identifier"):
                continue
            als, ale, _ = T.line_span(a.s, a.e)
            bls, ble, _ = T.line_span(b.s, b.e)
            ind = T.indent(a.s)
            l1, l2, v = aa.kids[0].text, bb.kids[0].text, aa.kids[-1].text
            yield Variant("chain-assign.merge", site(T, a) + ".ab", [(als, ble, f"{ind}{l1} = {l2} = {v};\n")], f"`{l1} = {l2} = {v};`")
            yield Variant("chain-assign.merge", site(T, a) + ".ba", [(als, ble, f"{ind}{l2} = {l1} = {v};\n")], f"`{l2} = {l1} = {v};`")


@prule("case-order.swap-labels", "regalloc reorder",
       "notes blood_spawnFatalHit (next try: forms that keep case 8 with 9: case order 9 before 8)")
def p_case_swap(T, ctx):
    for sw in T.by["switch_statement"]:
        body = next((k for k in sw.kids if k.kind == "compound_statement"), None)
        if body is None:
            continue
        cs = [k for k in body.kids if k.kind == "case_statement"]
        for a, b in zip(cs, cs[1:]):
            ma = re.match(r"case\s+([^:]+):\s*$", a.text)
            mb = re.match(r"case\s+([^:]+):", b.text)
            if not (ma and mb):
                continue  # a must be a bare label that falls into b
            va, vb = ma.group(1), mb.group(1)
            ea = (a.s + ma.start(1), a.s + ma.end(1), vb)
            eb = (b.s + mb.start(1), b.s + mb.end(1), va)
            yield Variant("case-order.swap-labels", site(T, a), [ea, eb], f"`case {va}: case {vb}:` -> `case {vb}: case {va}:`")


BARE_CASE = re.compile(r"case\s+([^:]+):\s*$")


def _default_group(T, sw):
    """(case statements of the switch body, the labels that share the default's body, the default) or None.

    `case 1: case 12: default: f();` and `default: case 12: f();` both give the label `case 12:`. A label must be a
    line of its own."""
    body = next((k for k in sw.kids if k.kind == "compound_statement"), None)
    if body is None:
        return None
    cs = [k for k in body.kids if k.kind == "case_statement"]
    di = next((i for i, k in enumerate(cs) if re.match(r"default\s*:", k.text)), None)
    if di is None:
        return None
    group = []
    i = di - 1
    while i >= 0 and BARE_CASE.match(cs[i].text):
        group.insert(0, cs[i])
        i -= 1
    i = di + 1
    if re.match(r"default\s*:\s*$", cs[di].text):
        while i < len(cs) and BARE_CASE.match(cs[i].text):
            group.append(cs[i])
            i += 1
    return cs, [k for k in group if T.line_span(k.s, k.e)[2]], cs[di]


@prule("case-label.drop-default", "regalloc reorder branch",
       "notes blood_spawnFatalHit round 3 (M7): of the labels 1, 12 and 13 on the default body only two are in the "
       "ROM (the ECTS jump table has an explicit case 12 and no case 13); a label on the default body is natural code")
def p_case_drop(T, ctx):
    for sw in T.by["switch_statement"]:
        g = _default_group(T, sw)
        if g is None:
            continue
        for k in g[1]:
            ls, le, _ = T.line_span(k.s, k.e)
            yield Variant("case-label.drop-default", site(T, k), [(ls, le, "")],
                          f"drop `{k.text.strip()}`: its body is the default body, so every value reaches the same code")


@prule("case-label.add-default", "regalloc reorder branch",
       "notes blood_spawnFatalHit round 3 (M7): the labels on the default body change the register choice, and every "
       "value reaches the same code; the inverse of case-label.drop-default")
def p_case_add(T, ctx):
    for sw in T.by["switch_statement"]:
        g = _default_group(T, sw)
        if g is None:
            continue
        cs, _, dflt = g
        labels = [re.match(r"case\s+([^:]+):", k.text) for k in cs if k is not dflt]
        vals = [_int_literal(m.group(1)) if m else None for m in labels]
        ls = T.line_span(dflt.s, dflt.e)[0]
        if not vals or None in vals or T.text[ls:dflt.s].strip():
            continue  # a label that is not a number (an enum, a macro), or a default that is not at a line start
        lo, hi = min(vals), max(vals)
        gaps = sorted(set(range(lo, hi + 1)) - set(vals)) if hi - lo < 4096 else []
        new = (gaps if len(gaps) <= 8 else []) + [hi + 1] + ([lo - 1] if lo > 0 else [])
        hexa = any(m.group(1).strip().lower().startswith("0x") for m in labels)
        ind = T.indent(dflt.s)
        for v in new:
            lab = f"case 0x{v:X}:" if hexa else f"case {v}:"
            yield Variant("case-label.add-default", f"{site(T, dflt)}:{v}", [(ls, ls, f"{ind}{lab}\n")],
                          f"add `{lab}` to the default body (a value that already goes there)")


@prule("same-line.if-join", "reorder branch",
       "MATCHING.md 'same-line if (++k == n) k = 0; (the -g3 line numbers steer as1)'; cookbook 'The source line layout changes the schedule'",
       cls="device:same-line",
       default=False)
def p_oneline_if(T, ctx):
    for k in T.by["if_statement"]:
        if any(c.kind == "else_clause" for c in k.kids) or len(k.kids) < 2:
            continue
        body = k.kids[1]
        if body.kind != "compound_statement" or len(body.kids) != 1 or body.kids[0].kind not in ("expression_statement", "return_statement", "break_statement"):
            continue
        if "\n" not in body.text:
            continue
        cnode, c = cond_text(k)
        yield Variant("same-line.if-join", site(T, k), [(body.s, body.e, body.kids[0].text)], f"`if ({c[:30]}) {body.kids[0].text[:30]}` on one line")


@prule("zero-literal.float-to-int", "regalloc insdel",
       "notes camera_updatePitch (`dz < 0`: the int literal keeps the float zero out of the shared register)")
def p_zero_literal(T, ctx):
    for n in T.by["number_literal"]:
        if n.text not in ("0.0f", "0.0F") or n.parent is None or n.parent.kind != "binary_expression":
            continue
        op = T.text[n.parent.kids[0].e:n.parent.kids[-1].s].strip() if len(n.parent.kids) == 2 else ""
        if op not in ("<", ">", "<=", ">=", "==", "!="):
            continue
        yield Variant("zero-literal.float-to-int", site(T, n), [(n.s, n.e, "0")], f"`{n.parent.text}` with the literal 0")


FLOAT_TYPE = re.compile(r"^\s*(?:(?:static|register|const|extern)\s+)*(?:f32|f64|float|double)\b")
FLOAT_TEXT = re.compile(r"(?<![\w.])(?:\d+\.\d*|\.\d+)(?:[eE][-+]?\d+)?[fF]?(?![\w.])|(?<![\w.])\d+[fF](?!\w)"
                        r"|\(\s*(?:f32|f64|float|double)\s*\)")


def _float_names(T):
    """The names that a float declaration of the function declares (locals, parameters, arrays and pointers too)."""
    names = set()
    for d in T.by["declaration"] + T.by["parameter_declaration"]:
        m = FLOAT_TYPE.match(d.text)
        if m:
            names |= set(re.findall(r"[A-Za-z_]\w*", re.sub(r"=[^,;]*", "", d.text[m.end():])))
    return names


def _op(n):
    """The operator of a binary expression node (with two operand nodes), else None."""
    if n is None or n.kind != "binary_expression" or len(n.kids) != 2:
        return None
    return n.t.text[n.kids[0].e:n.kids[1].s].strip()


def _shift_sites(T, op):
    """(node, operand, power) of the binary expressions `x * 2^k` (op "*", also `2^k * x`) or `x << k` (op "<<"),
    for k from 1 to 8. A site is skipped when the operand has no name (a constant), when the factor has a suffix
    (`x * 4U` is unsigned, `x << 2` is not), or when the text shows a float operand (a float literal, a float cast,
    a float local or parameter). A float field, global or call result is not seen: its variant does not compile."""
    floats = _float_names(T)
    for n in T.by["binary_expression"]:
        if _op(n) != op:
            continue
        a, lit = n.kids
        if op == "*" and a.kind == "number_literal" and lit.kind != "number_literal":
            a, lit = lit, a
        v = _int_literal(lit.text) if lit.kind == "number_literal" else None
        if v is None or v <= 0 or (op == "*" and (v & (v - 1) or not re.match(r"^(?:0[xX][0-9a-fA-F]+|\d+)$", lit.text.strip()))):
            continue
        k = v.bit_length() - 1 if op == "*" else v
        if not 1 <= k <= 8 or not any(i.kind == "identifier" for i in T.nodes if a.s <= i.s and i.e <= a.e):
            continue
        names = set(re.findall(r"[A-Za-z_]\w*", re.sub(r"\b0[xX][0-9a-fA-F]+\w*", "", a.text)))
        if op == "*" and (FLOAT_TEXT.search(a.text) or names & floats):
            continue
        yield n, a, k


SHIFT_SAFE = ("<", ">", "<=", ">=", "==", "!=", "&", "^", "|", "&&", "||")


def _shift_variants(T, rule, sites):
    """One variant per expression text of a line: every copy of it on the line changes together (a macro argument
    is copied into its expansion, and the source has it once). Then one variant for the whole line, when it has
    more than one such expression (the four corners of a rectangle)."""
    groups = collections.OrderedDict()
    for n, rep in sites:
        groups.setdefault((T.lineno(n.s), re.sub(r"\s+", " ", n.text)), []).append((n, rep))
    lines = collections.OrderedDict()
    for (ln, tx), g in groups.items():
        rep = g[0][1]
        yield Variant(rule, f"L{ln}:{g[0][0].kids[0].e}", [(n.s, n.e, r) for n, r in g],
                      f"`{tx[:40]}` -> `{rep[:40]}`" + (f" ({len(g)} copies)" if len(g) > 1 else ""))
        lines.setdefault(ln, []).extend(g)
    for ln, g in lines.items():
        outer = [(n, r) for n, r in g if not any(m is not n and m.s <= n.s and n.e <= m.e for m, _ in g)]
        if len({re.sub(r"\s+", " ", n.text) for n, _ in outer}) > 1:
            yield Variant(rule, f"L{ln}.line", [(n.s, n.e, r) for n, r in outer], f"all {len(outer)} on line {ln}")


@prule("mul-shift.to-shift", "regalloc reorder insdel",
       "notes hud_drawMultiplayerHud round 3 (FB4): the tank rectangle has `y << 2`; with `y * 4` it shares the "
       "expression of the bar block above it, and the registers and order of the loop's set-up change. A multiply by "
       "a power of two and a shift give the same instructions, but not the same expression",
       default=False)
def p_mul_to_shift(T, ctx):
    sites = []
    for n, a, k in _shift_sites(T, "*"):
        p = n.parent
        op = _op(p)
        safe = p is None or p.kind in ("parenthesized_expression", "argument_list", "init_declarator", "expression_statement",
                                       "return_statement", "conditional_expression", "comma_expression") \
            or (p.kind == "assignment_expression" and p.kids and p.kids[0] is not n) \
            or (p.kind == "subscript_expression" and p.kids and p.kids[0] is not n) \
            or op in SHIFT_SAFE or (op in ("<<", ">>") and p.kids[0] is n)
        sites.append((n, f"{a.text} << {k}" if safe else f"({a.text} << {k})"))
    yield from _shift_variants(T, "mul-shift.to-shift", sites)


@prule("mul-shift.to-mul", "regalloc reorder insdel",
       "notes hud_drawMultiplayerHud round 3 (FB4); the inverse of mul-shift.to-shift",
       default=False)
def p_shift_to_mul(T, ctx):
    sites = []
    for n, a, k in _shift_sites(T, "<<"):
        x = f"({a.text})" if a.kind == "binary_expression" and _op(a) not in ("*", "/", "%") else a.text
        sites.append((n, f"{x} * {1 << k}"))
    yield from _shift_variants(T, "mul-shift.to-mul", sites)


@prule("truthy.add-ne0", "regalloc insdel branch", "cookbook 'Plain truthiness' (inverse: the asm has the extra move)",
       default=False)
def p_truthy_add(T, ctx):
    for k in T.by["if_statement"] + T.by["while_statement"]:
        cnode, c = cond_text(k)
        if cnode is None or len(cnode.kids) != 1:
            continue
        x = cnode.kids[0]
        if x.kind in ("identifier", "field_expression", "subscript_expression"):
            yield Variant("truthy.add-ne0", site(T, k), [(x.e, x.e, " != 0")], f"`{x.text} != 0`")


@prule("loop-form.do-to-while", "branch insdel regalloc",
       "MATCHING.md 'Guarded do/while: if (c) { do {...} while (c); } == while (c) {...}: prefer while'")
def p_do_to_while(T, ctx):
    for k in T.by["do_statement"]:
        body = next((c for c in k.kids if c.kind == "compound_statement"), None)
        cnode = next((c for c in k.kids if c.kind == "parenthesized_expression"), None)
        if body is None or cnode is None:
            continue
        yield Variant("loop-form.do-to-while", site(T, k), [(k.s, k.e, f"while {cnode.text} {body.text}")], f"do/while {cnode.text[:30]} -> while")


@prule("loop-form.for-to-while", "branch insdel regalloc reorder",
       "cookbook 'while (i--) blocks the unrolling that for triggers'; MATCHING.md loop idioms")
def p_for_to_while(T, ctx):
    for k in T.by["for_statement"]:
        body = k.kids[-1] if k.kids else None
        if body is None or body.kind != "compound_statement" or any(c.kind == "continue_statement" for c in T.nodes if body.s <= c.s and c.e <= body.e):
            continue
        head = T.text[k.s:body.s]
        m = re.match(r"for\s*\((.*)\)\s*$", head, re.S)
        if not m:
            continue
        r = split_top(m.group(1), [";"])
        if not r or len(r[1]) != 3:
            continue
        init, cond, upd = r[1]
        if not cond or not upd:
            continue
        ls, le, clean = T.line_span(k.s, k.e)
        if not clean or "\n" not in body.text:
            continue
        ind = T.indent(k.s)
        tls = T.line_span(body.e - 1, body.e)[0]
        inner = T.indent(body.kids[0].s) if body.kids else ind + "    "
        edits = [(k.s, body.s, (f"{init};\n{ind}" if init else "") + f"while ({cond}) "), (tls, tls, f"{inner}{upd};\n")]
        yield Variant("loop-form.for-to-while", site(T, k), edits, f"for ({init}; {cond}; {upd}) -> while")


@prule("list-walk.block-next", "branch insdel reorder",
       "notes sprite_resetActorTrackers round 3 (G5): `while (p != NULL) { T *next = p->next; ...; p = next; }`: the block that "
       "declares next ends after `p = next`, so as1 fills the latch's delay slot from the target (branch-likely)")
def p_list_walk(T, ctx):
    ds = decls(T)
    un = unique_names(T, ds)
    for k in T.by["for_statement"]:
        body = k.kids[-1] if k.kids else None
        if body is None or body.kind != "compound_statement" or not body.kids:
            continue
        if any(c.kind == "continue_statement" for c in T.nodes if body.s <= c.s and c.e <= body.e):
            continue
        m = re.match(r"for\s*\((.*)\)\s*$", T.text[k.s:body.s], re.S)
        r = split_top(m.group(1), [";"]) if m else None
        if not r or len(r[1]) != 3:
            continue
        init, cond, upd = (x.strip() for x in r[1])
        mu = re.match(r"^(\w+)\s*=\s*(\w+)$", upd)
        mi = re.match(r"^(\w+)\s*=\s*(.+)$", init, re.S)
        if not (mu and mi and mi.group(1) == mu.group(1)):
            continue
        ptr, nxt = mu.group(1), mu.group(2)
        d = un.get(nxt)
        first = body.kids[0]
        if d is None or d.init or d.arr or first.kind != "expression_statement" or not first.kids or first.kids[0].kind != "assignment_expression":
            continue
        a = first.kids[0]
        if assign_op(a) != "=" or a.kids[0].text != nxt:
            continue
        us = uses(T, d)
        if any(not (k.s <= n.s and n.e <= k.e) for n in us):
            continue
        dls, dle, dclean = T.line_span(d.node.s, d.node.e)
        fls, fle, fclean = T.line_span(first.s, first.e)
        kls, kle, kclean = T.line_span(k.s, k.e)
        if not (dclean and fclean and kclean) or "\n" not in body.text:
            continue
        ind = T.indent(k.s)
        inner = T.indent(first.s)
        tls = T.line_span(body.e - 1, body.e)[0]
        rhs = a.kids[-1].text
        head = [(k.s, body.s, f"{init};\n{ind}while ({cond}) "), (tls, tls, f"{inner}{upd};\n"), (dls, dle, "")]
        decl = f"{d.type} {d.ptr}{nxt}"
        yield Variant("list-walk.block-next", site(T, k) + ".init", head + [(fls, fle, f"{inner}{decl} = {rhs};\n")],
                      f"walk of `{ptr}`: while loop, `{decl} = {rhs};` declared in the loop body, `{upd};` last")
        yield Variant("list-walk.block-next", site(T, k) + ".assign", head + [(fls, fle, f"{inner}{decl};\n{inner}{nxt} = {rhs};\n")],
                      f"walk of `{ptr}`: while loop, `{decl};` declared in the loop body, `{upd};` last")


# ----------------------------------------------------------------------------- declarative rules
def load_rules(path=None):
    """{rule id: {symptoms, source, cls, default, kind}} of the declarative rules, read from the YAML text.

    Each document must have an `id: <family>.<variant>`, `language: c`, a `rule:`, a `fix:` and the two comment
    lines `# symptoms:` (words of SYMPTOMS) and `# source:`; `# default: off` switches a rule off by default.
    Raises ValueError on a document that breaks this."""
    meta = {}
    for k, doc in enumerate((path or RULES).read_text().split("\n---\n"), 1):
        mid = re.search(r"^id: (\S+)$", doc, re.M)
        if not mid:
            if doc.strip() and not all(l.startswith("#") or not l.strip() for l in doc.splitlines()):
                raise ValueError(f"rule document {k}: no id")
            continue
        rid = mid.group(1)
        ms = re.search(r"^# symptoms: (.*)$", doc, re.M)
        src = re.search(r"^# source: (.*)$", doc, re.M)
        if not re.match(r"^[a-z][a-z0-9-]*\.[a-z0-9-]+$", rid):
            raise ValueError(f"{rid}: a rule id is <family>.<variant>")
        if rid in meta:
            raise ValueError(f"{rid}: defined twice")
        if not ms or not src:
            raise ValueError(f"{rid}: needs `# symptoms:` and `# source:` lines")
        bad = [w for w in ms.group(1).split() if w not in SYMPTOMS]
        if bad or not ms.group(1).split():
            raise ValueError(f"{rid}: unknown symptoms {bad}")
        for key in ("language: c", "rule:", "fix:"):
            if not re.search(r"^%s" % re.escape(key), doc, re.M):
                raise ValueError(f"{rid}: no `{key}`")
        meta[rid] = dict(symptoms=ms.group(1).split(), source=src.group(1), cls="natural", kind="ast-grep fix",
                         default=not re.search(r"^# default: off\s*$", doc, re.M))
    return meta


def all_rules(path=None):
    """The declarative, the procedural and the file-level rules (layout.py): {rule id: metadata}."""
    import layout
    meta = load_rules(path)
    for k, v in P_RULES.items():
        if k in meta:
            raise ValueError(f"{k}: a declarative and a procedural rule share the id")
        meta[k] = dict(symptoms=v["symptoms"], source=v["source"], cls=v["cls"], default=v["default"],
                       kind="node queries + Python edit")
    for k, v in layout.RULES.items():
        if k in meta:
            raise ValueError(f"{k}: a file-level rule shares its id with another rule")
        meta[k] = dict(symptoms=v["symptoms"], source=v["source"], cls=v["cls"], default=v["default"], kind=layout.KIND)
    return meta


def file_rules():
    """The ids of the file-level rules: `idiom.py layout` runs them, not `idiom.py run`."""
    import layout
    return set(layout.RULES)


def enabled_rules(meta, all_rules_on=False, only=None):
    """The ids to run: the default-on rules, or all of them, or the ids and families named in `only`."""
    if only:
        return {k for k in meta if k in only or k.split(".")[0] in only}
    return {k for k, v in meta.items() if all_rules_on or v["default"]}


def d_variants(T, tmpdir, enabled=None):
    for m in ag_scan(RULES, T.text, tmpdir):
        if m.get("replacement") is None or (enabled is not None and m["ruleId"] not in enabled):
            continue
        ro = m.get("replacementOffsets") or m["range"]["byteOffset"]
        s, e = ro["start"], ro["end"]
        rep = m["replacement"]
        if T.text[s:e] == rep:
            continue
        yield Variant(m["ruleId"], f"L{T.lineno(s)}:{s}", [(s, e, rep)], f"`{T.text[s:e][:50]}` -> `{rep[:50]}`")


def p_variants(T, ctx, enabled=None):
    for name, r in P_RULES.items():
        if enabled is not None and name not in enabled:
            continue
        try:
            yield from list(r["fn"](T, ctx))
        except Exception as e:  # noqa: BLE001  a rule bug must not stop the run
            print(f"  rule {name} failed: {e!r}", file=sys.stderr)


def gen_variants(text, ctx, enabled=None):
    """(tree, variants) of every enabled rule at every match site of the function text."""
    T = Tree(text, ctx["tmp"])
    if T.body is None:
        return T, []
    return T, list(d_variants(T, ctx["tmp"], enabled)) + list(p_variants(T, ctx, enabled))
