"""layout.py - the file-level rule of the idiom stage: where the initialized data definitions of a file stand.

IDO's code generator (ugen) does not start each function with clean tree memory. It frees its tree heap after a
function, and the next function of the file gets the same nodes in the same order, with bytes that the earlier
function left in them. Some of those bytes decide code: ugen does not write the memory-type bits of an operator
node, and a store through a pointer keeps or drops ugen's cached loads by those bits. So a function can match
alone and differ in its file, and the fix is the number of tree nodes in an earlier function.

Each initialized data definition at file scope is one node (a `comm` record) of the function after it. Moving the
definition to another place between functions changes no byte of data when the order of the definitions stays,
but it moves the node indexes of the function after the old place (-1) and of the function after the new place
(+1). Measured and explained in $CONKER_WS/permuter-results/tools-ugen-trace/README.txt; the precedent is
beam_drawBolt (debug), which matched when three handler tables moved to just before their readers.

No function-level rule can find this: the change is outside every function and changes no instruction of its
own. So the rule works on the whole C file and the stage scores the whole object, in each version:

  - parse() reads the file's top level by text (comments, strings and the #else arms blanked, as strip_defs
    does in idiom.py): functions, data definitions with an initializer, other declarations, directives;
  - a definition may move when it stands alone at file scope (not under #if) and the move keeps the order of
    all the initialized definitions and the set of functions that read it before and after it. It never passes a
    barrier: a function with an initialized static, or an #if block with a definition in any arm. IDO writes no
    symbol for a static, so the data digest can not see a static trade places with a moved definition;
  - layouts() gives the layouts: each definition before its first reader (`data-place.reader`, alone and in
    sets) and at the other places between functions (`data-place.gap`). Only the number of definitions in front
    of each function matters to ugen, so layouts with the same counts are one layout (the first one, which has
    the most definitions before their readers, is kept);
  - idiom.py layout builds each layout for each version and keeps it only if its data digest is the start form's:
    the data symbols at the same offsets, the order of the functions, the same bytes and relocations in .data,
    .rodata and .bss. Then it compares every function of the object with the main tree's build of the object (the
    ROM's bytes), and for a zero also the code with its relocated immediates, where each static's offset shows.

This module needs no build and no ROM.
"""
import itertools
import re

RULES = {
    "data-place.reader": dict(
        symptoms=["regalloc", "insdel"], default=True, cls="natural",
        source="notes of beam_drawBolt (debug), FB3 round 3: three handler tables before their only readers; "
               "permuter-results/tools-ugen-trace"),
    "data-place.gap": dict(
        symptoms=["regalloc", "insdel"], default=True, cls="natural",
        source="the same notes: every place between functions that keeps the .data order (forms C, E, F, K, L)"),
}
KIND = "file layout, whole object (idiom.py layout)"

IDENT = re.compile(r"[A-Za-z_]\w*")
MACRO_CALL = re.compile(r"[A-Z][A-Z0-9_]*\s*\(")
# a function head with a word after its parameters: `int f(void) NOATTR {` or `ALIGNED(8) {`
ATTR_HEAD = re.compile(r"\)\s*[A-Za-z_]\w*(?:\s*\([^()]*\))?\s*$")
# an initialized static in a function body: data that a moved definition must not pass (IDO names no static)
LOCAL_STATIC = re.compile(r"\bstatic\b[^;{}()]*=")
# a K&R definition up to a `;` of its parameter declarations: `f(a, b) int a; char *b` (no call after the list)
KNR_HEAD = re.compile(r"\b[A-Za-z_]\w*\s*\(\s*[A-Za-z_]\w*(?:\s*,\s*[A-Za-z_]\w*)*\s*\)"
                      r"(?:\s*[A-Za-z_][\w\s*\[\],]*;)*\s*[A-Za-z_][\w\s*\[\],]*$")
KEYWORDS = {"static", "const", "volatile", "extern", "register", "unsigned", "signed", "struct", "union", "enum",
            "int", "char", "short", "long", "float", "double", "void", "typedef", "inline"}


# ----------------------------------------------------------------------------- the top level of a C file
def blank(src):
    """(code, flat): two copies of src with the same length and lines. In `code` comments, string and character
    literals and directive lines are spaces. `flat` is `code` with the #elif and #else arms blanked too, so that an
    `if (...) {` written once per version has one brace. `comment` is the set of positions inside comments."""
    n = len(src)
    out = list(src)
    comment = bytearray(n)
    directives = []   # (start, end, word)
    i, line_start = 0, True
    while i < n:
        c = src[i]
        if line_start and c in " \t":
            i += 1
            continue
        if line_start and c == "#":
            j = i
            while j < n and src[j] != "\n":
                if src[j] == "\\" and j + 1 < n and src[j + 1] == "\n":
                    j += 2
                    continue
                j += 1
            m = re.match(r"#\s*(\w+)", src[i:j])
            directives.append((i, j, m.group(1) if m else ""))
            for k in range(i, j):
                if out[k] != "\n":
                    out[k] = " "
            i = j
            continue
        line_start = False
        if c == "\n":
            line_start = True
            i += 1
        elif src.startswith("/*", i):
            j = src.find("*/", i + 2)
            j = n if j < 0 else j + 2
            for k in range(i, j):
                comment[k] = 1
                if out[k] != "\n":
                    out[k] = " "
            i = j
        elif src.startswith("//", i):
            j = src.find("\n", i)
            j = n if j < 0 else j
            for k in range(i, j):
                comment[k] = 1
                out[k] = " "
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and src[j] != c and src[j] != "\n":
                j += 2 if src[j] == "\\" else 1
            for k in range(i, min(j + 1, n)):
                out[k] = " "
            i = j + 1
        else:
            i += 1
    code = "".join(out)
    flat = list(code)
    stack = []   # per open #if: the position where its blanked arm starts, or None
    for s, e, w in directives:
        if w in ("if", "ifdef", "ifndef"):
            stack.append(None)
        elif w in ("elif", "else") and stack:
            if stack[-1] is None:
                stack[-1] = e
        elif w == "endif" and stack:
            arm = stack.pop()
            if arm is not None:
                for k in range(arm, s):
                    if flat[k] != "\n":
                        flat[k] = " "
    return code, "".join(flat), comment, directives


class Item:
    """One top-level item: kind func, data (a definition with an initializer), decl or pp (a directive)."""
    __slots__ = ("kind", "s", "e", "cond", "name", "names", "word")

    def __init__(self, kind, s, e, cond, name="", names=(), word=""):
        self.kind, self.s, self.e, self.cond, self.name, self.names, self.word = kind, s, e, cond, name, list(names), word

    def __repr__(self):
        return f"<{self.kind} {self.name or ','.join(self.names) or self.word} {self.s}:{self.e} cond={self.cond}>"


def _depth0(text, ch):
    d = 0
    for c in text:
        if c in "([{":
            d += 1
        elif c in ")]}":
            d -= 1
        elif c == ch and d == 0:
            return True
    return False


def _split0(text, ch):
    parts, d, last = [], 0, 0
    for i, c in enumerate(text):
        if c in "([{":
            d += 1
        elif c in ")]}":
            d -= 1
        elif c == ch and d == 0:
            parts.append(text[last:i])
            last = i + 1
    parts.append(text[last:])
    return parts


def _definition_in(text):
    """Whether C text (one arm of an #if) holds a data definition with an initializer, at its top level or as a
    static in a function. The arm is parsed alone, with its own #if arms."""
    items, code = parse(text)[:2]
    return any(it.kind == "data" for it in items) or bool(LOCAL_STATIC.search(code))


def declared_names(decl):
    """The names that a declaration (blanked text, without the final `;`) declares: for each declarator, the last
    identifier after the parameter lists are dropped (`s32 (*tbl[])(Obj *o) = {...}` declares tbl)."""
    head = decl
    names = []
    for part in _split0(head, ","):
        lhs = _split0(part, "=")[0]
        prev = None
        while prev != lhs:   # drop parameter lists: a parenthesized group that does not start with `*`
            prev = lhs
            lhs = re.sub(r"\((?!\s*\*)[^()]*\)", " ", lhs)
        lhs = re.sub(r"\[[^\]]*\]", " ", lhs)
        ids = [t for t in IDENT.findall(lhs) if t not in KEYWORDS]
        if ids:
            names.append(ids[-1])
    return names


def parse(src):
    """The top-level items of a C file, in order. Text only: no compiler and no ast-grep."""
    code, flat, comment, directives = blank(src)
    events = []
    for s, e, w in directives:
        if w in ("if", "ifdef", "ifndef"):
            events.append((s, 1))
        elif w == "endif":
            events.append((s, -1))

    def cond_at(pos):
        return sum(d for p, d in events if p < pos)

    items, i, n = [], 0, len(flat)
    knr = re.compile(r"\)\s*(?:[^;{}()=]*;\s*)+$")
    while i < n:
        if flat[i].isspace():
            i += 1
            continue
        s, paren, brace, kind = i, 0, 0, None
        while i < n:
            c = flat[i]
            if c in "([":
                paren += 1
            elif c in ")]":
                paren -= 1
                if paren == 0 and brace == 0 and kind is None and MACRO_CALL.match(flat, s, i):
                    i += 1   # a top-level macro call with no `;`, such as GLOBAL_ASM(...): an item of its own
                    kind = "macro"
                    break
            elif c == "{":
                if brace == 0 and paren == 0 and kind is None:
                    head = flat[s:i]
                    if _depth0(head, "="):
                        kind = "init"
                    elif re.search(r"\)\s*$", head) or knr.search(head) or ATTR_HEAD.search(head):
                        kind = "func"
                    else:
                        kind = "type"
                brace += 1
            elif c == "}":
                brace -= 1
                if brace == 0 and kind == "func":
                    i += 1
                    break
            elif c == ";" and brace == 0 and paren == 0:
                head = flat[s:i]
                if kind is None and KNR_HEAD.search(head) and not _depth0(head, "="):
                    i += 1   # a K&R parameter declaration: the function body follows
                    continue
                i += 1
                break
            i += 1
        text = flat[s:i]
        if kind == "func":
            head = text[:text.index("{")]
            first = head.find("(")
            ids = IDENT.findall(head[:first]) if first > 0 else []
            items.append(Item("func", s, i, cond_at(s), name=ids[-1] if ids else ""))
        elif re.match(r"\s*(typedef|extern)\b", text) or not _depth0(text.rstrip().rstrip(";"), "="):
            items.append(Item("decl", s, i, cond_at(s), names=declared_names(text.rstrip().rstrip(";"))))
        else:
            items.append(Item("data", s, i, cond_at(s), names=declared_names(text.rstrip().rstrip(";"))))
    for s, e, w in directives:   # the directives between items (a directive inside an item belongs to it)
        if not any(it.s <= s < it.e for it in items):
            items.append(Item("pp", s, e, cond_at(s), word=w))
    items.sort(key=lambda it: it.s)
    return items, code, comment, directives


# ----------------------------------------------------------------------------- lines
def line_start(src, pos):
    return src.rfind("\n", 0, pos) + 1


def line_end(src, pos):
    """The position after the newline of the line that holds pos (or the end of the text)."""
    j = src.find("\n", pos)
    return len(src) if j < 0 else j + 1


def _comment_line(src, comment, ls):
    le = line_end(src, ls)
    body = [k for k in range(ls, le) if not src[k].isspace()]
    return bool(body) and all(comment[k] for k in body)


def _blank_line(src, ls):
    return ls < len(src) and src[ls:line_end(src, ls)].strip() == ""


def leading_comment(src, comment, pos):
    """The start of the comment lines directly above the line of pos (no blank line between), or its line start."""
    ls = line_start(src, pos)
    while ls > 0:
        prev = line_start(src, ls - 1)
        if not _comment_line(src, comment, prev):
            break
        ls = prev
    return ls


# ----------------------------------------------------------------------------- the file model
class File:
    """The parsed file: its functions, its initialized definitions, which of them may move, and where to."""

    def __init__(self, src):
        self.src = src
        self.items, code, comment, directives = parse(src)
        self.code = code
        self.funcs = [it for it in self.items if it.kind == "func"]
        self.data = [it for it in self.items if it.kind == "data"]
        self.comment = comment
        # readers: the functions whose body names the definition (in any arm of an #if)
        self.readers = {}
        for d in self.data:
            pats = [re.compile(r"\b%s\b" % re.escape(x)) for x in d.names]
            self.readers[d.s] = [k for k, f in enumerate(self.funcs) if any(p.search(code, f.s, f.e) for p in pats)]
        # anchors: (gap, position). Gap g is the place in front of function g (len(funcs): the end of the file).
        anchors = {}
        for it in self.items:
            if it.cond != 0 or it.kind not in ("func", "pp") or (it.kind == "pp" and it.word not in ("if", "ifdef", "ifndef")):
                continue
            g = self.gap_of(it.s)
            pos = leading_comment(src, comment, it.s)
            if g not in anchors or pos > anchors[g]:
                anchors[g] = pos
        anchors[len(self.funcs)] = len(src)
        self.anchors = anchors
        self.barriers = self._barriers(directives)
        self.units = {d.s: self._unit(d) for d in self.data}

    def _barriers(self, directives):
        """[(start, end)] of what no definition may pass, because the data guard can not see it move: a function
        with an initialized static, and a top-level #if block with a data definition or such a static in any arm
        (the parse sees only the first arm). IDO writes no symbol for a static, so a static that trades places
        with another of the same bytes keeps the data digest."""
        code = self.code
        out = [(f.s, f.e) for f in self.funcs if LOCAL_STATIC.search(code, f.s, f.e)]
        inside = [(it.s, it.e) for it in self.items if it.kind != "pp"]
        top = [(s, e, w) for s, e, w in directives if not any(a <= s < b for a, b in inside)]
        depth, start, arms = 0, None, []
        for s, e, w in top:
            if w in ("if", "ifdef", "ifndef"):
                if depth == 0:
                    start, arms = s, [e]
                depth += 1
            elif w in ("elif", "else") and depth == 1:
                arms += [s, e]
            elif w == "endif" and depth > 0:
                depth -= 1
                if depth == 0:
                    arms.append(s)
                    spans = list(zip(arms[0::2], arms[1::2]))
                    if any(_definition_in(self.src[a:b]) for a, b in spans):
                        out.append((start, e))
        return sorted(out)

    def crosses(self, d, g):
        """Whether d, moved to gap g, passes a barrier."""
        a, b = sorted((d.s, self.anchors[g]))
        return any(a < s and e <= b for s, e in self.barriers)

    def gap_of(self, pos):
        """The number of functions that start before pos: a definition at pos is a node of function gap_of(pos)."""
        return sum(1 for f in self.funcs if f.s < pos)

    def _unit(self, d):
        """(start, end, removal end) of the text that moves with d, or None when d may not move: d stands alone on
        its lines and outside #if. Its comment moves with it when the comment is its own (the next item is not a
        definition, or a blank line follows d)."""
        src = self.src
        ls = line_start(src, d.s)
        le = line_end(src, d.e - 1)
        if d.cond != 0 or src[ls:d.s].strip() or self._after_on_line(d, le):
            return None
        if "{" in _split0(self.code[d.s:d.e], "=")[0]:
            return None   # a body before the `=` (a struct defined in the definition, or a function head misread)
        idx = self.items.index(d)
        nxt = self.items[idx + 1] if idx + 1 < len(self.items) else None
        start = ls
        own = nxt is None or nxt.kind != "data" or _blank_line(src, le)
        if own:
            start = leading_comment(src, self.comment, d.s)
        rem = le
        if start > 0 and _blank_line(src, line_start(src, start - 1)) and (le >= len(src) or _blank_line(src, le)):
            rem = line_end(src, le) if le < len(src) else le
        return start, le, rem

    def _after_on_line(self, d, le):
        rest = range(d.e, le)
        return any(not self.src[k].isspace() and not self.comment[k] for k in rest)

    def name(self, d):
        return ",".join(d.names)

    def allowed(self, d):
        """The gaps that d may move to alone: no reader crosses it, and it stays between the definitions around it."""
        if self.units.get(d.s) is None:
            return []
        cur = self.gap_of(d.s)
        rs = self.readers[d.s]
        lo = max([r + 1 for r in rs if r < cur], default=0)
        hi = min([r for r in rs if r >= cur], default=len(self.funcs))
        k = self.data.index(d)
        prev_e = self.data[k - 1].e if k > 0 else -1
        next_s = self.data[k + 1].s if k + 1 < len(self.data) else len(self.src) + 1
        return [g for g in sorted(self.anchors)
                if lo <= g <= hi and g != cur and prev_e < self.anchors[g] <= next_s and not self.crosses(d, g)]

    def reader_gap(self, d):
        """The gap just before the first reader after d, or None."""
        cur = self.gap_of(d.s)
        later = [r for r in self.readers[d.s] if r >= cur]
        return min(later) if later else None

    # a layout: {definition start: gap}
    def valid(self, layout):
        """The definitions keep their order, none crosses a reader or a barrier, and each moved one may move."""
        keys = []
        for k, d in enumerate(self.data):
            g = layout.get(d.s)
            if g is None:
                keys.append((d.s, k))
                continue
            if self.units.get(d.s) is None or g not in self.anchors:
                return False
            cur = self.gap_of(d.s)
            rs = self.readers[d.s]
            if any(min(cur, g) <= r < max(cur, g) for r in rs) or self.crosses(d, g):
                return False
            keys.append((self.anchors[g], k))
        return [k for _, k in sorted(keys)] == list(range(len(self.data)))

    def counts(self, layout):
        """The number of definitions in front of each function (the node shift that ugen sees)."""
        c = [0] * (len(self.funcs) + 1)
        for d in self.data:
            g = layout.get(d.s, self.gap_of(d.s))
            c[g] += 1
        return tuple(c)

    def edits(self, layout):
        """Text edits for a layout: remove each moved definition (with its own comment) and insert it before the
        comment of the function of its gap. Two at one place keep their order."""
        out = []
        for d in self.data:
            g = layout.get(d.s)
            if g is None:
                continue
            start, le, rem = self.units[d.s]
            unit = self.src[start:le]
            if not unit.endswith("\n"):
                unit += "\n"
            out.append((start, rem, ""))
            pos = self.anchors[g]
            out.append((pos, pos, ("\n" + unit) if pos >= len(self.src) else unit + "\n"))
        return out

    def apply(self, layout):
        edits = sorted(enumerate(self.edits(layout)), key=lambda x: (x[1][0], x[1][1], x[0]))
        out, pos = [], 0
        for _, (s, e, r) in edits:
            if s < pos:
                return None
            out.append(self.src[pos:s])
            out.append(r)
            pos = e
        out.append(self.src[pos:])
        return "".join(out)

    def describe(self, layout):
        parts = []
        for d in self.data:
            g = layout.get(d.s)
            if g is None:
                continue
            where = self.funcs[g].name if g < len(self.funcs) else "the end of the file"
            parts.append(f"{self.name(d)} before {where}" if g < len(self.funcs) else f"{self.name(d)} at {where}")
        return "; ".join(parts)

    def rule_of(self, layout):
        """data-place.reader when every moved definition is just before its first reader, else data-place.gap."""
        moved = [d for d in self.data if d.s in layout]
        return "data-place.reader" if all(self.reader_gap(d) == layout[d.s] for d in moved) else "data-place.gap"


def options(F, d):
    """The gaps that d may stand in when the other definitions may move too: no reader crosses it. Its own gap first."""
    cur = F.gap_of(d.s)
    if F.units.get(d.s) is None:
        return [cur]
    rs = F.readers[d.s]
    lo = max([r + 1 for r in rs if r < cur], default=0)
    hi = min([r for r in rs if r >= cur], default=len(F.funcs))
    return [cur] + [g for g in sorted(F.anchors) if lo <= g <= hi and g != cur and not F.crosses(d, g)]


def every(F, cap=3000, steps=300000, upto=None):
    """Every layout that keeps the order of the definitions, one per count vector, the start layout's left out; or
    None when there are more than cap of them (or the walk takes more than `steps` steps). The layouts that put
    every moved definition before its first reader come first, then the ones with fewer moves.

    upto: the index of a function. Only the counts up to it can change its code (the state goes forward), so the
    layouts are then one per count vector up to that function, and a definition that leaves for a later place
    goes to the first place after it."""
    opts = [options(F, d) for d in F.data]
    if upto is not None:
        opts = [[o[0]] + [g for g in o[1:] if g <= upto] + [g for g in o[1:] if g > upto][:1] for o in opts]
    key = (lambda c: c[:upto + 1]) if upto is not None else (lambda c: c)
    found, seen, n = [], set(), [0]

    def walk(k, last, lay):
        n[0] += 1
        if n[0] > steps or len(found) > cap * 20:
            return
        if k == len(F.data):
            if lay and F.valid(lay):
                found.append(dict(lay))
            return
        d = F.data[k]
        cur = opts[k][0]
        for g in opts[k]:
            pos = d.s if g == cur else F.anchors[g]
            if pos < last:
                continue
            if g != cur:
                lay[d.s] = g
            walk(k + 1, pos, lay)
            lay.pop(d.s, None)

    walk(0, -1, {})
    if n[0] > steps or len(found) > cap * 20:
        return None
    found.sort(key=lambda lay: (F.rule_of(lay) != "data-place.reader", len(lay)))
    seen.add(key(F.counts({})))
    out = []
    for lay in found:
        c = key(F.counts(lay))
        if c not in seen:
            seen.add(c)
            out.append((F.rule_of(lay), lay))
    return out if len(out) <= cap else None


def reach(F):
    """The gaps that some layout can give a definition: the places where the rule can add a node."""
    out = set()
    for k, d in enumerate(F.data):
        for g in options(F, d)[1:]:
            lay = {d.s: g}
            # the definitions before d that would stand after it go to the same gap, and those after it that would
            # stand before it too; the move is possible when that layout is valid
            for j, e in enumerate(F.data):
                if j < k and e.s > F.anchors[g] or j > k and e.s < F.anchors[g]:
                    lay[e.s] = g
            if F.valid(lay):
                out.add(g)
    return out


def layouts(F, reader_limit=4096):
    """[(rule, layout)] of the first round, one per count vector, the start layout's vector left out:
    1. the definitions before their first readers: every set of them (small sets first);
    2. one definition at each other gap that it may take alone;
    3. the last m definitions of a run (definitions in one gap) together at a later gap."""
    seen = {F.counts({})}
    out = []

    def add(layout):
        if not F.valid(layout):
            return
        c = F.counts(layout)
        if c in seen:
            return
        seen.add(c)
        out.append((F.rule_of(layout), dict(layout)))

    movable = [d for d in F.data if F.units.get(d.s) is not None]
    R = [d for d in movable if F.reader_gap(d) is not None and F.reader_gap(d) != F.gap_of(d.s)]
    sets = itertools.chain.from_iterable(itertools.combinations(R, size) for size in range(1, len(R) + 1))
    for sub in itertools.islice(sets, reader_limit):
        add({d.s: F.reader_gap(d) for d in sub})
    for d in movable:
        for g in F.allowed(d):
            add({d.s: g})
    runs = {}
    for d in movable:
        runs.setdefault(F.gap_of(d.s), []).append(d)
    for g0, run in runs.items():
        for m in range(2, len(run) + 1):
            tail = run[-m:]
            hi = min(F.reader_gap(d) if F.reader_gap(d) is not None else len(F.funcs) for d in tail)
            for g in sorted(F.anchors):
                if g0 < g <= hi:
                    add({d.s: g for d in tail})
    return out


def extend(F, layout, seen):
    """The layouts with one more definition moved, or one moved definition at another gap."""
    out = []
    for d in F.data:
        if F.units.get(d.s) is None:
            continue
        cur = F.gap_of(d.s)
        for g in sorted(F.anchors):
            if g == layout.get(d.s, cur):
                continue
            nl = dict(layout)
            if g == cur:
                nl.pop(d.s, None)
            else:
                nl[d.s] = g
            if not nl or not F.valid(nl):
                continue
            c = F.counts(nl)
            if c in seen:
                continue
            seen.add(c)
            out.append((F.rule_of(nl), nl))
    return out
