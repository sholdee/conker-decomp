#!/usr/bin/env python3
"""Count the matching devices in the C code and fail if a count is above its limit (a ratchet).

    devicecheck.py [CODE_DIR [LIMIT_FILE]] [--base BASE_LIMIT_FILE] [--allow ALLOW_FILE]
                   [--allow-base BASE_ALLOW_FILE] [--base-tree BASE_CODE_DIR] [--list [CLASS]]

CODE_DIR is the code tree (default: conker/ next to tools/). LIMIT_FILE has one line `CLASS COUNT`
for each class (default: tools/devices_max.txt). The check fails:
- if a count is above the base limit (BASE_LIMIT_FILE, or LIMIT_FILE when --base is not given),
- if a count is below the base limit and LIMIT_FILE does not give the new count: a change that
  removes devices lowers the limit in the same change.
CI passes the base branch's limit file as --base and the change's own file as LIMIT_FILE. So a change
can lower a limit, but a higher limit must be merged on its own first (CONTRIBUTING.md, "Matching
devices"). --list prints every site of CLASS (default: all classes) as `conker/file:line: class`; a site
that the allow-list exempts is marked `(allowed: ...)`. ALLOW_FILE, BASE_ALLOW_FILE and BASE_CODE_DIR: see
"The allow-list".

What is read: every .c and .h file under CODE_DIR/src and CODE_DIR/include, libultra's sources
(src/libultra) too. Not read: include/2.0L, the SDK's headers, whose typedefs and macros are the
SDK's own (the `volatile` hardware types vu8..vs64, the address arithmetic of OS_K0_TO_PHYSICAL and
gSPLookAt), and CODE_DIR/lib, upstream ultralib's headers as they are (AGENTS.md, "libultra from
ultralib"). Comments, string literals and character literals are not code.

Port edits. An `#ifdef NATIVE_PORT` or `#ifndef NATIVE_PORT` site holds a change for the native port (port/), which no
ROM build compiles. Only its original side is read: the `#else` branch of `#ifdef`, or nothing without one, and the
first branch of `#ifndef`. Version conditionals inside and around a site are read as below. A site in another form
(`#if defined(NATIVE_PORT)`, an `#elif`, a definition of the name) fails the check. So does a file with port edits
whose conditionals line continuations or block comments cut (port_edit_faults).

Preprocessor conditionals. A version conditional is an `#if` that tests VERSION (`#if VERSION ==
VERSION_EU`, `#if VERSION >= VERSION_US`), with its `#elif` and `#else` branches. A file that has one
is read once for each version of include/version.h (VERSION_ECTS, VERSION_DEBUG, VERSION_US,
VERSION_EU): each read takes the branches that the version compiles, so every branch of a version
conditional is read (a branch that no version compiles is dead code and is not). The test may span
continuation lines; it is evaluated with C's rules, and a test that the checker cannot read (anything
but integers, VERSION names, parentheses, !, comparisons, && and ||) fails the check. A site counts once,
however many of the reads find it: a device in a branch is a device in the source, and a device on a
line that all versions share is not counted four times. Of every other conditional only the first
branch is read, except that the branch of an `#if 0` is skipped and its `#else` is read. Each read
follows one path through the conditionals, so its braces stay balanced. Macro bodies are read for the
expression classes (raw_offset, byte_pun, cast_view, volatile), not for the statement classes
(pad_uncommented, empty_stmt): `do {} while (0)` is the macro idiom.

The classes. Each cast is counted in one class. A cast that fits several is counted as byte_pun
first, then raw_offset, then cast_view; a volatile cast only as volatile. An outer pointer cast is a cast of
its own: `*(s8 *)((u8 *)&x - 4)` is a byte_pun (the inner cast) and a cast_view (the outer one, read at
index 0), as `((s8 *)((u8 *)&x - 4))[0]` is. To count such an access once is a follow-up.
- matching_comments: each `matching:` in a comment (CONTRIBUTING.md, "Code that exists only to
  match"). It goes up when a device is added, so a new device needs its limit raised first.
- raw_offset: a byte pointer cast (`u8 *`, `s8 *`, `char *`, `unsigned char *`, `signed char *`, also
  const) plus or minus an integer literal: `(u8 *)p + 0x24`, `*(s16 *)((u8 *)p + 8)`,
  `memcpy((u8 *)fx + 0x28, ...)`. The literal must be the whole right operand: `(u8 *)p + 4 * i`
  (a variable offset over packed data) is not counted.
- byte_pun: a read or write through a pointer cast of an address `&x`: `*(u8 *)&x`, `((u8 *)&x)[3]`,
  `*((u8 *)&x + 3)`, `*(s16 *)((u8 *)&x + 2)`, `*(s32 *)&f` (the bits of a float). "Through" means
  that the cast pointer, after any enclosing parentheses, pointer casts and `+`/`-` of an integer
  literal, is dereferenced with `*` or `[...]`. A member access `((T *)&x)->field` (a struct view of
  a data area) is not counted.
- cast_view: a pointer cast of a value that is not `&x`, read at an integer literal index:
  `((T *)p)[N]`, `*((T *)p + N)`, `&((T *)p)[N]`, and `*(T *)p` (also `*((T *)p)`), which reads index 0.
  A variable index (`((s16 *)tab)[i * 3 + j]`) is not counted. What the cast takes may hold a variable:
  `*(s32 *)(timers + off)` and `*(T *)((u8 *)p + i * 8)` are read at index 0, and are counted.
- pad_uncommented: a local in a function body that is never named again in its scope and whose name
  starts with `pad`, `unused` or `dummy` (any case), without a `matching:` comment that covers it
  (see Source.pad_is_covered). A local with such a name that is used (`OSContPad *pad`) is not a pad.
  Unused locals with other names are not counted.
- volatile: each `volatile` keyword in code. In the game every one is a device.
- empty_stmt, in function bodies:
  - `if (N)` with N an integer literal (`if (1)`, `if (0)`), whatever its branches hold,
  - an empty `if` branch with no `else`: `if (x) {}`, `if (x);`, `else if (x) {}` at the end of a
    chain (`if (x) {} else {...}` is a branch, not a no-op, and is not counted),
  - an empty `else`: `else {}`, `else ;`,
  - `while (0)`, as a loop or as the end of `do ... while (0)`,
  - a `;` that is a statement of its own (after `{`, `;` or the `}` of a block), and an empty block
    `{}` that is a statement of its own.
  Not counted: the `;` after a label (`end:;`, needed before a `}`), and empty loop bodies
  (`while (busy()) {}`, `for (...);`).

The allow-list. tools/devicecheck_allow.tsv lists reviewed sites of the expression classes that are not
devices; they are not counted. A row is (file, function, class, access, reason), with the function `#define
NAME` for a site in a macro body and `-` outside any function, and the access as --list reads it (a space only
between two words or numbers: `*(u32*)address`). A line number is not part of the key, so a line move does not
break a row. Two equal sites in one function need two equal rows. The rows that exempt sites are those of
BASE_ALLOW_FILE (default: the list next to this script, so CI uses the trusted copy, as tools/linkcheck.py
does). ALLOW_FILE is the change's own list (default: tools/devicecheck_allow.tsv next to CODE_DIR). The check
fails if a row of the change's own list matches no site (so the list cannot go stale), or if the change
removes a row whose site is still there. A row of the change's own list that the base does not have is new.
It exempts its site only in place of a base row that the change removes with its site, one for one, and
only for a move or a rename (rename.py and mvfile.py edit the list). Both rows have the same class, and
either the same access in a file or a function (or both) that replaces the old one, or the same file and
function with an access that differs in one identifier that replaces the old one (the rename of a global). A
new name replaces an old one only if the old one is no longer in the code tree and the new one was not in the
base branch's tree, BASE_CODE_DIR (default: conker/ next to this script, the trusted tree in CI). A site
outside any function is never renamed. A move or a rename takes every site of its access along, so the check
fails if a paired row's file still has a counted site of the same class and access, and counts the paired
site. The check prints a NOTE for every new row, with the row it replaces. Any other new row is a change to
the gate, which needs the owner's approval and a pull request of its own (CONTRIBUTING.md, "Matching
devices"); its site counts until the row is merged.

Known hits that are not devices and that the allow-list does not hold (they are counted and the limits
include them; --list shows them):
- libultra's own code (src/libultra, marked `(SDK)` in --list): the hardware register stores of
  io/aisetnextbuf.c and the `volatile` status of io/leointerrupt.c, the float bit reads of the gu
  files, the buffer arithmetic of the audio library, and the `if (0)`/`if (1)`, empty branches and
  bare `;` of the SDK's compiled-out debug code (audio player, io/sptask.c and others).
- raw_offset sites that step through packed data rather than reach a field: the script command
  pointer (objscript.c, `+ 1`), the save entry table after its header (savedata.c, `+ 8`) and the
  audio microcode after rspboot (audiomgr.c, `+ 0xD0`).
- byte_pun `((s32 *)&heap_free)[0]`/`[1]` in particle_spawnLavaBallBurst (sprayobjects.c) is the
  original anti-tamper patch of heap_free. Do not change it (CONTRIBUTING.md, "Anti-tamper checks").
- byte_pun `*(s8 *)&dl[i]` (the opcode byte of a display list command) and `*(s32 *)&f` (the bits of
  a float) are common idioms of the time; they are counted because the C cannot tell them from a
  device. The same idiom in cast_view (`*(s8 *)gfx`) is in the allow-list, because the owner's review
  that made the list covered only cast_view sites.
"""
import argparse
import bisect
import re
import sys
from collections import Counter
from pathlib import Path

CLASSES = ("matching_comments", "raw_offset", "byte_pun", "cast_view", "pad_uncommented", "volatile",
           "empty_stmt")
SDK_PATHS = ("src/libultra/",)
SKIPPED = ("include/2.0L/",)

BYTE_TYPES = {("u8",), ("s8",), ("char",), ("unsigned", "char"), ("signed", "char")}
QUALIFIERS = {"const", "volatile"}
TYPE_WORDS = {"unsigned", "signed", "struct", "union", "enum", "short", "long", "int", "char", "float", "double",
              "void"}
KEYWORDS = {"return", "goto", "break", "continue", "case", "default", "if", "else", "while", "do", "for", "switch",
            "sizeof", "typedef", "extern"}
PAD_NAME = re.compile(r"(?i)(pad|unused|dummy)")
INT_LIT = re.compile(r"(0[xX][0-9a-fA-F]+|\d+)[uUlL]*$")
PUNCT = sorted("... <<= >>= -> ++ -- << >> <= >= == != && || *= /= %= += -= &= ^= |= ##".split(), key=len, reverse=True)
TOKEN = re.compile(r"\s*(?:([A-Za-z_]\w*)|(\.?\d[\w.]*(?:[eE][+-][\w.]*)?)|(\"[^\"\n]*\"|'[^'\n]*')|("
                   + "|".join(re.escape(p) for p in PUNCT) + r"|[^\s\w]))")


class Tok:
    __slots__ = ("kind", "text", "pos")

    def __init__(self, kind, text, pos):
        self.kind, self.text, self.pos = kind, text, pos


def int_literal(tok):
    return tok.kind == "num" and INT_LIT.match(tok.text) is not None


def strip(text):
    """Blank comments and the contents of string and character literals (newlines stay, so offsets and
    line numbers do not change). Return (code, [(start, end, comment text)])."""
    out = list(text)
    comments = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            comments.append((i, j, text[i:j]))
            first = i
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            comments.append((i, j, text[i:j]))
            first = i
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            j = min(j + 1, n)
            first = i + 1
            for k in range(first, j - 1):
                if out[k] != "\n":
                    out[k] = " "
            i = j
            continue
        else:
            i += 1
            continue
        for k in range(first, j):
            if out[k] != "\n":
                out[k] = " "
        i = j
    return "".join(out), comments


VERSION_TEST = re.compile(r"(?:el)?if\b.*\bVERSION\b")
PORT_SITE = re.compile(r"ifn?def\s+NATIVE_PORT")
CONDITIONAL = re.compile(r"\s*(?:#|%:)\s*(?:if|ifdef|ifndef|elif|else|endif)\b")


def port_edit_faults(text, stripped=None):
    """[(line, reason)] of the forms that a file with port edits must not have: the C preprocessor reads them, but a
    reader that goes line by line can take the wrong side of a site. A file without port edits has none. Only the
    comment of an `#ifdef NATIVE_PORT` line can run onto the next lines, which are not on the original side.
    stripped is strip(text)."""
    if not re.search(r"\bNATIVE_PORT\b", re.sub(r"\\[ \t]*\n", "", text)):
        return []
    code, comments = stripped or strip(text)
    lines, faults = code.split("\n"), []
    begins, ends = set(), set()  # 0-based lines where a block comment of more than one line begins and ends
    for start, end, body in comments:
        if body.startswith("//") and body.rstrip().endswith("\\"):
            faults.append((text.count("\n", 0, start) + 1, "a line continuation ends a // comment"))
        elif "\n" in body:
            begins.add(text.count("\n", 0, start))
            ends.add(text.count("\n", 0, end))
    i = 0
    while i < len(lines):
        first, joined = i, lines[i]
        while joined.rstrip().endswith("\\") and i + 1 < len(lines):
            i += 1
            joined = joined.rstrip()[:-1] + lines[i]
            if CONDITIONAL.match(lines[i]):
                faults.append((i + 1, "a conditional after a line continuation"))
        directive = re.match(r"\s*(?:#|%:)\s*(\w+)(.*)", joined)
        if directive:
            word = directive.group(1)
            port = PORT_SITE.fullmatch((word + directive.group(2)).strip())
            if not re.match(rf"\s*#\s*{word}\b(?!\\)", lines[first]):
                faults.append((first + 1, f"a line continuation or a digraph in the word of #{word}"))
            elif word in ("ifdef", "ifndef", "else", "endif") and i > first:
                faults.append((first + 1, f"#{word} runs over more than one line"))
            elif CONDITIONAL.match(joined) and first in ends:
                faults.append((first + 1, f"a block comment of an earlier line ends on the line of #{word}"))
            elif CONDITIONAL.match(joined) and not (port and word == "ifdef") and first in begins:
                faults.append((first + 1, f"a block comment on the line of #{word} runs onto the next line"))
            elif not port and re.search(r"\bNATIVE_PORT\b", joined) and i > first:
                faults.append((first + 1, f"NATIVE_PORT in a #{word} of more than one line"))
        elif re.match(r"\s*(?:#|%:)\s*$", joined) and first in begins:
            faults.append((first + 1, "a block comment between the # and the word of a directive"))
        i += 1
    return sorted(faults)


def check_port_edits(text, where, stripped=None):
    """Stop at the first of port_edit_faults."""
    for line, reason in port_edit_faults(text, stripped):
        sys.exit(f"FAIL: {where}:{line}: cannot read the port edits of this file: {reason}. Write each conditional on "
                 "one line, with no part of a longer comment.")


def version_values(code_dir):
    """The VERSION_<V> values that include/version.h defines, {name: value}."""
    path = code_dir / "include" / "version.h"
    values = {m.group(1): int(m.group(2), 0) for m in
              re.finditer(r"^\s*#\s*define\s+(VERSION_\w+)\s+(\w+)", path.read_text(encoding="latin-1"), re.M)}
    if not values:
        sys.exit(f"FAIL: {path} defines no VERSION_<V> values.")
    return values


def version_test(directive, word, version, values, where):
    """Evaluate the condition of the version conditional `#if`/`#elif` directive for VERSION = version, as
    the C preprocessor does: integers, VERSION and VERSION_<V> names (an unknown name is 0), parentheses,
    `!`, the comparisons, `&&` and `||`, with C's precedence. Anything else fails the check."""
    toks = re.findall(r"\d+|\w+|&&|\|\||[<>=!]=|[<>()!]|\S", directive[len(word):])
    pos = 0

    def fail():
        sys.exit(f"FAIL: {where}: cannot read the version conditional `#{directive}`; devicecheck.py reads "
                 "only VERSION, VERSION_<V> names, integers, parentheses, !, comparisons, && and ||.")

    def peek():
        return toks[pos] if pos < len(toks) else None

    def take():
        nonlocal pos
        pos += 1
        return toks[pos - 1]

    def unary():
        t = take() if peek() is not None else fail()
        if t == "!":
            return int(not unary())
        if t == "(":
            v = binary(0)
            if peek() != ")":
                fail()
            take()
            return v
        if t.isdigit():
            return int(t)
        if t == "VERSION":
            return version
        if re.fullmatch(r"VERSION_\w+", t):
            return values.get(t, 0)
        fail()

    levels = (("||",), ("&&",), ("==", "!="), ("<", ">", "<=", ">="))
    ops = {"||": lambda a, b: int(bool(a or b)), "&&": lambda a, b: int(bool(a and b)),
           "==": lambda a, b: int(a == b), "!=": lambda a, b: int(a != b), "<": lambda a, b: int(a < b),
           ">": lambda a, b: int(a > b), "<=": lambda a, b: int(a <= b), ">=": lambda a, b: int(a >= b)}

    def binary(level):
        if level == len(levels):
            return unary()
        v = binary(level + 1)
        while peek() in levels[level]:
            op = take()
            v = ops[op](v, binary(level + 1))
        return v

    result = binary(0)
    if pos != len(toks):
        fail()
    return bool(result)


def preprocess(code, version=None, values=None, where=""):
    """Blank the preprocessor directives and the conditional branches that are not read. With a version,
    the branches of a version conditional that that version compiles are read; without one, its first. Of a port
    edit, the original side is read.
    Return (code, the set of 1-based line numbers that are not read, [(offset, #define body, macro name)])."""
    lines = code.split("\n")
    starts = [0]
    for line in lines:
        starts.append(starts[-1] + len(line) + 1)
    blank = set()   # 0-based lines to blank
    unread = set()  # 0-based lines in branches that are not read
    stack = []      # per open conditional: [reading this branch, a branch was already read, it is a port edit]
    macros = []
    i = 0
    while i < len(lines):
        reading = all(s[0] for s in stack)
        if not lines[i].lstrip().startswith("#"):
            if not reading:
                blank.add(i)
                unread.add(i)
            i += 1
            continue
        j = i
        while lines[j].rstrip().endswith("\\") and j + 1 < len(lines):
            j += 1
        directive = " ".join(l.rstrip().rstrip("\\") for l in lines[i:j + 1]).strip()[1:].strip()
        word = re.match(r"\w*", directive).group(0)
        versioned = version is not None and word in ("if", "elif") and VERSION_TEST.match(directive)
        port = PORT_SITE.fullmatch(directive) is not None
        if (not port and word in ("if", "ifdef", "ifndef", "elif", "define", "undef")
                and re.search(r"\bNATIVE_PORT\b", directive)) or (word == "elif" and stack and stack[-1][2]):
            sys.exit(f"FAIL: {where}:{i + 1}: cannot read the port edit `#{directive}`; devicecheck.py reads only "
                     "`#ifdef NATIVE_PORT` and `#ifndef NATIVE_PORT`, each with at most one `#else`.")
        if word in ("if", "ifdef", "ifndef"):
            if port:
                take = word == "ifndef"
            elif versioned:
                take = version_test(directive, word, version, values, f"{where}:{i + 1}")
            else:
                take = not (word == "if" and re.fullmatch(r"if\s*\(?\s*0\s*\)?", directive) is not None)
            stack.append([take, take, port])
        elif word == "elif" and versioned and stack:
            take = not stack[-1][1] and version_test(directive, word, version, values, f"{where}:{i + 1}")
            stack[-1][0] = take
            stack[-1][1] = stack[-1][1] or take
        elif word in ("elif", "else") and stack:
            stack[-1][0] = not stack[-1][1]
            stack[-1][1] = True
        elif word == "endif" and stack:
            stack.pop()
        elif word == "define" and reading:
            head = re.match(r"define\s+(\w+)(\([^)]*\))?", directive)
            if head:
                macros.append((starts[i], directive[head.end():], head.group(1)))
        for k in range(i, j + 1):
            blank.add(k)
            if not reading:
                unread.add(k)
        i = j + 1
    out = [re.sub(r"[^\n]", " ", l) if k in blank else l for k, l in enumerate(lines)]
    return "\n".join(out), {k + 1 for k in unread}, macros


def tokenize(code, base=0):
    toks = []
    pos, n = 0, len(code)
    while pos < n:
        m = TOKEN.match(code, pos)
        if not m or m.end() == pos:
            break
        for kind, group in (("id", 1), ("num", 2), ("str", 3), ("p", 4)):
            if m.group(group):
                toks.append(Tok(kind, m.group(group), base + m.start(group)))
                break
        pos = m.end()
    return toks


def match_close(toks, i):
    """Index of the bracket that closes toks[i] ('(', '[' or '{'), or len(toks)."""
    opening = toks[i].text
    closing = {"(": ")", "[": "]", "{": "}"}[opening]
    depth = 0
    for k in range(i, len(toks)):
        if toks[k].text == opening:
            depth += 1
        elif toks[k].text == closing:
            depth -= 1
            if depth == 0:
                return k
    return len(toks)


def match_open(toks, i):
    """Index of the bracket that opens toks[i] (')' or ']'), or -1."""
    closing = toks[i].text
    opening = {")": "(", "]": "["}[closing]
    depth = 0
    for k in range(i, -1, -1):
        if toks[k].text == closing:
            depth += 1
        elif toks[k].text == opening:
            depth -= 1
            if depth == 0:
                return k
    return -1


def parse_cast(toks, i):
    """If toks[i] opens a pointer cast `(qualifiers type *...)` or `(type (*)[N])`, return
    (index of its ')', base type words, the cast has volatile)."""
    if i < 0 or i >= len(toks) or toks[i].text != "(":
        return None
    k = i + 1
    words = []
    while k < len(toks) and toks[k].kind == "id":
        words.append(toks[k].text)
        k += 1
    base = [w for w in words if w not in QUALIFIERS]
    if not base or any(w in KEYWORDS for w in base):
        return None
    if len(base) > 1 and not all(w in TYPE_WORDS for w in base[:-1]):
        return None
    stars = 0
    while k < len(toks) and (toks[k].text == "*" or toks[k].text in QUALIFIERS):
        stars += toks[k].text == "*"
        k += 1
    if k < len(toks) and stars == 0 and toks[k].text == "(":  # pointer to array or function: (T (*)[2])
        end = match_close(toks, k)
        inner = [t.text for t in toks[k + 1:end]]
        if inner == ["*"] and end + 1 < len(toks) and toks[end + 1].text in ("[", "("):
            k = match_close(toks, end + 1) + 1
            stars = 1
    if stars == 0 or k >= len(toks) or toks[k].text != ")":
        return None
    return k, tuple(base), any(toks[x].text == "volatile" for x in range(i, k))


def parse_operand(toks, i):
    """Parse the operand of a cast at toks[i]: prefix operators, a primary, postfix operators.
    Return (index after it, it starts with '&')."""
    k = i
    while k < len(toks) and toks[k].text in ("&", "*", "-", "!", "~"):
        k += 1
    amp = k > i and toks[i].text == "&"
    if k >= len(toks):
        return k, amp
    if toks[k].text == "(":
        cast = parse_cast(toks, k)
        if cast:
            return parse_operand(toks, cast[0] + 1)[0], amp
        k = match_close(toks, k) + 1
    elif toks[k].kind in ("id", "num", "str"):
        k += 1
    else:
        return k, amp
    while k < len(toks):
        t = toks[k].text
        if t in ("->", ".") and k + 1 < len(toks):
            k += 2
        elif t in ("[", "("):
            k = match_close(toks, k) + 1
        elif t in ("++", "--"):
            k += 1
        else:
            break
    return k, amp


def is_unary_star(toks, k):
    """Is toks[k] a '*' that dereferences (not a multiplication)?"""
    if k < 0 or toks[k].text != "*":
        return False
    if k == 0:
        return True
    prev = toks[k - 1]
    if prev.text == ")":
        return is_cast_close(toks, k - 1)
    if prev.kind == "p":
        return prev.text not in ("]", "++", "--")
    return prev.text in ("return", "case", "sizeof", "else", "do")


SCALAR_TYPEDEF = re.compile(r"[usf]\d+$")


def is_cast_close(toks, k):
    """Does the ')' at toks[k] close a cast, as in `(s8)*p` or `(T *)*pp`?"""
    o = match_open(toks, k)
    inner = toks[o + 1:k]
    if o < 0 or not inner or inner[0].kind != "id" or any(t.text not in ("*", "const", "volatile") and t.kind != "id"
                                                         for t in inner):
        return False
    if o > 0 and (toks[o - 1].kind in ("id", "num") or toks[o - 1].text in (")", "]")) \
            and toks[o - 1].text not in KEYWORDS:
        return False  # a call or an operand: f(x) * y
    words = [t.text for t in inner if t.kind == "id"]
    return any(t.text == "*" for t in inner) or len(words) > 1 or words[0] in TYPE_WORDS \
        or SCALAR_TYPEDEF.match(words[0]) is not None


def literal_term(toks, k):
    """If toks[k:] is `+ N` or `- N` with N an integer literal that is the whole right operand, return
    the index after N."""
    if k + 1 >= len(toks) or toks[k].text not in ("+", "-") or not int_literal(toks[k + 1]):
        return None
    if k + 2 < len(toks) and toks[k + 2].text in ("*", "/", "%", "[", "(", ".", "->", "++", "--"):
        return None
    return k + 2


def access(toks, start, end):
    """The cast expression toks[start:end] gives a pointer. Walk out through `+ N`, enclosing parentheses
    and pointer casts. Return (it is dereferenced, at an integer literal index or offset, it has `+ N`
    before any outer cast, (first, end) of the whole access). A `*` dereference reads index 0, so
    `*(T *)p` is read at an integer literal index, as `((T *)p)[0]` is."""
    offset = own_offset = False
    outer_cast = False
    while True:
        nxt = literal_term(toks, end)
        if nxt is not None:
            offset = True
            own_offset = own_offset or not outer_cast
            end = nxt
            continue
        before = start - 1
        if before >= 0 and toks[before].text == ")":
            outer = parse_cast(toks, match_open(toks, before))
            if outer and outer[0] == before:
                start = match_open(toks, before)  # an outer pointer cast: (T *)(...)
                outer_cast = True
                continue
        if before >= 0 and toks[before].text == "(" and match_close(toks, before) == end:
            start, end = before, end + 1
            continue
        break
    if end < len(toks) and toks[end].text == "[":
        close = match_close(toks, end)
        return True, offset or (close == end + 2 and int_literal(toks[end + 1])), own_offset, (start, close + 1)
    if is_unary_star(toks, start - 1):
        return True, True, own_offset, (start - 1, end)
    return False, False, own_offset, (start, end)


def expression_text(toks, span):
    """The tokens of span as one string, with a space only between two words or numbers: `*(u32*)addr`."""
    out = []
    for k in range(*span):
        if out and toks[k].kind in ("id", "num") and toks[k - 1].kind in ("id", "num"):
            out.append(" ")
        out.append(toks[k].text)
    return "".join(out)


def expression_sites(toks):
    """Yield (class, token index, text of the access) for byte_pun, raw_offset and cast_view."""
    for i, t in enumerate(toks):
        if t.text != "(":
            continue
        cast = parse_cast(toks, i)
        if not cast:
            continue
        close, base, vol = cast
        if vol:
            continue  # counted as volatile
        end, amp = parse_operand(toks, close + 1)
        if end == close + 1:
            continue  # nothing follows: a declarator or a parameter list, not a cast
        deref, literal_access, own_offset, span = access(toks, i, end)
        if amp and deref:
            yield "byte_pun", i, expression_text(toks, span)
        elif base in BYTE_TYPES and own_offset:
            yield "raw_offset", i, expression_text(toks, span)
        elif not amp and deref and literal_access:
            yield "cast_view", i, expression_text(toks, span)


class Structure:
    """The braces of the main token stream: their kinds ('func', 'block', 'init', 'aggr'), which tokens
    are in a function body, and the paren depth of each token."""

    def __init__(self, toks):
        self.toks = toks
        self.kind, self.close_of, self.open_of, self.parent = {}, {}, {}, {}
        self.in_func = [False] * len(toks)
        self.block_of = [None] * len(toks)
        self.paren = [0] * len(toks)
        stack = []
        paren = 0
        func_depth = 0
        for i, t in enumerate(toks):
            self.paren[i] = paren
            self.block_of[i] = stack[-1] if stack else None
            self.in_func[i] = func_depth > 0
            if t.text in ("(", "["):
                paren += 1
            elif t.text in (")", "]"):
                paren = max(0, paren - 1)
            elif t.text == "{":
                kind = self._kind(i, stack)
                self.kind[i] = kind
                self.parent[i] = stack[-1] if stack else None
                func_depth += kind == "func"
                stack.append(i)
            elif t.text == "}" and stack:
                o = stack.pop()
                func_depth -= self.kind[o] == "func"
                self.close_of[o], self.open_of[i] = i, o

    def _kind(self, i, stack):
        toks = self.toks
        p = toks[i - 1].text if i > 0 else ""
        parent = self.kind[stack[-1]] if stack else None
        if p == "=" or (parent == "init" and p in ("{", ",")):
            return "init"
        if p in ("struct", "union", "enum") or (i > 1 and toks[i - 1].kind == "id"
                                                 and toks[i - 2].text in ("struct", "union", "enum")):
            return "aggr"
        if parent is None:
            return "func" if p in (")", ";") else "aggr"
        if parent == "aggr":
            return "aggr"
        return "block"

    def is_block_close(self, i):
        return self.kind.get(self.open_of.get(i)) in ("block", "func")


def empty_sites(toks, st):
    """Yield the token indices of the empty statements in function bodies."""
    for i, t in enumerate(toks):
        if not st.in_func[i]:
            continue
        nxt = toks[i + 1].text if i + 1 < len(toks) else ""
        if t.text == "if" and nxt == "(":
            c = match_close(toks, i + 1)
            cond = toks[i + 2:c]
            if len(cond) == 1 and int_literal(cond[0]):
                yield i
                continue
            body_end = None
            if c + 1 < len(toks) and toks[c + 1].text == ";":
                body_end = c + 1
            elif c + 2 < len(toks) and toks[c + 1].text == "{" and toks[c + 2].text == "}":
                body_end = c + 2
            if body_end is not None and not (body_end + 1 < len(toks) and toks[body_end + 1].text == "else"):
                yield i
        elif t.text == "else" and (nxt == ";" or (nxt == "{" and i + 2 < len(toks) and toks[i + 2].text == "}")):
            yield i
        elif t.text == "while" and nxt == "(" and i + 3 < len(toks) and toks[i + 3].text == ")" \
                and int_literal(toks[i + 2]) and int(INT_LIT.match(toks[i + 2].text).group(1), 0) == 0:
            yield i
        elif t.text == ";" and st.paren[i] == 0:
            p = toks[i - 1]
            if (p.text == ";" or (p.text == "{" and st.kind.get(i - 1) in ("block", "func"))
                    or (p.text == "}" and st.is_block_close(i - 1))):
                yield i
        elif t.text == "{" and st.kind.get(i) == "block" and nxt == "}":
            p = toks[i - 1]
            if p.text in (";", ":") or (p.text == "{" and st.kind.get(i - 1) in ("block", "func")) \
                    or (p.text == "}" and st.is_block_close(i - 1)):
                yield i


def declarators(toks, i, end):
    """If toks[i:end] (end at its ';') is a declaration, return the token indices of its declarator
    names; else None."""
    k = i
    while k < end and toks[k].kind == "id" and toks[k].text not in KEYWORDS:
        k += 1
    words = k - i
    if words == 0 or (k < end and toks[k].text not in ("*", ",", "=", "[")):
        return None
    if k < end and toks[k].text == "*":
        if all(toks[x].text in QUALIFIERS for x in range(i, k)):
            return None
    elif words < 2:
        return None
    else:
        k -= 1  # the last word is the first declarator's name
    names = []
    pos = k
    while pos < end:
        j = pos
        while j < end and toks[j].text in ("*", "(", "const", "volatile"):
            j += 1
        if j >= end or toks[j].kind != "id":
            return names or None
        names.append(j)
        j += 1
        while j < end and toks[j].text != ",":
            if toks[j].text in ("(", "[", "{"):
                j = match_close(toks, j)
            j += 1
        pos = j + 1
    return names


class Source:
    """One read of a file: for a version (a VERSION_<V> value), or for none (the first branch of each
    conditional)."""

    def __init__(self, rel, text, stripped, version=None, values=None):
        self.rel = rel
        self.line_starts = [0] + [m.end() for m in re.finditer("\n", text)]
        check_port_edits(text, rel, stripped)
        code, comments = stripped
        self.code, unread, self.macros = preprocess(code, version, values, rel)
        self.code_lines = self.code.split("\n")
        self.comments = [c for c in comments if self.line(c[0]) not in unread]
        self.comment_lines = {}
        for s, e, txt in self.comments:
            for ln in range(self.line(s), self.line(max(s, e - 1)) + 1):
                self.comment_lines.setdefault(ln, []).append(txt)
        self.toks = tokenize(self.code)
        self.st = Structure(self.toks)

    def line(self, pos):
        return bisect.bisect_right(self.line_starts, pos)

    def has_matching(self, ln):
        return any("matching:" in c for c in self.comment_lines.get(ln, []))

    def sites(self):
        """Yield (class, line, key, where) for every site. The key (a file offset, and the token's index in a
        macro body) is the same in every read of the file, so a site that several reads find counts once.
        where is (function, text of the access) for the expression classes (the allow-list's key), else
        None. The function of a site in a macro body is `#define NAME`, and outside any function `-`."""
        for s, e, txt in self.comments:
            for m in re.finditer("matching:", txt):
                yield "matching_comments", self.line(s + m.start()), s + m.start(), None
        for cls, i, text in expression_sites(self.toks):
            yield cls, self.line(self.toks[i].pos), self.toks[i].pos, (self.function_of(i), text)
        for t in self.toks:
            if t.text == "volatile":
                yield "volatile", self.line(t.pos), t.pos, None
        for off, body, name in self.macros:
            btoks = tokenize(body, off)
            for cls, i, text in expression_sites(btoks):
                yield cls, self.line(off), (off, i), (f"#define {name}", text)
            for i, t in enumerate(btoks):
                if t.text == "volatile":
                    yield "volatile", self.line(off), (off, i), None
        for ln, pos in self.pad_sites():
            yield "pad_uncommented", ln, pos, None
        for i in empty_sites(self.toks, self.st):
            yield "empty_stmt", self.line(self.toks[i].pos), self.toks[i].pos, None

    def params_open(self, fn):
        """The index of the '(' of the parameter list of the definition whose body opens at toks[fn]."""
        head = fn - 1
        while head > 0 and not (self.toks[head].text == ")" and self.st.paren[head] == 1):
            head -= 1  # K&R parameter declarations
        return match_open(self.toks, head)

    def function_of(self, i):
        """The name of the function whose body holds toks[i], or `-`."""
        fn = self.st.block_of[i]
        while fn is not None and self.st.kind.get(fn) != "func":
            fn = self.st.parent.get(fn)
        if fn is None:
            return "-"
        k = self.params_open(fn) - 1
        return self.toks[k].text if k >= 0 and self.toks[k].kind == "id" else "-"

    def pad_sites(self):
        toks, st = self.toks, self.st
        for i, t in enumerate(toks):
            if not st.in_func[i] or t.kind != "id" or st.paren[i] or t.text in KEYWORDS \
                    or st.kind.get(st.block_of[i]) not in ("block", "func"):
                continue  # not a statement in a function body (a struct member, say)
            p = toks[i - 1].text
            if not (p in (";", "{") or (p == "}" and st.is_block_close(i - 1))):
                continue
            end = i
            while end < len(toks) and not (toks[end].text in (";", "{", "}") and st.paren[end] == 0):
                end += 1
            if end >= len(toks) or toks[end].text != ";":
                continue
            for name in declarators(toks, i, end) or ():
                if PAD_NAME.match(toks[name].text) and self.is_unused(name, end) \
                        and not self.pad_is_covered(i, end, toks[name].text):
                    yield self.line(toks[name].pos), toks[name].pos

    def is_unused(self, name, end):
        """Is the local declared at toks[name] never named again in its scope?"""
        toks = self.toks
        stop = self.st.close_of.get(self.st.block_of[name], len(toks))
        return not any(toks[k].text == toks[name].text and toks[k - 1].text not in (".", "->")
                       for k in range(end, stop))

    def pad_is_covered(self, first_tok, end_tok, name):
        """A pad is covered by a `matching:` comment
        (a) on a line of its own declaration,
        (b) on a comment-only line in the run of lines directly above it in which each line is a
            declaration, a comment or blank, or at the end of a pad's declaration line in that run;
            the run ends at a statement, or at the line that opens the block, which counts with the
            comment lines directly above it (`{ // matching: ...` or a comment above the `{`),
        (c) anywhere in the function, if the comment names the pad by its own name, or
        (d) in the comment directly above the function definition, if that comment names pads: the
            word pad, pads, unused or dummy, or the pad's own name."""
        toks = self.toks
        first, last = self.line(toks[first_tok].pos), self.line(toks[end_tok].pos)
        if any(self.has_matching(ln) for ln in range(first, last + 1)):
            return True
        ln = first - 1
        while ln >= 1:
            code = self.code_lines[ln - 1].strip()
            if code == "":
                if self.has_matching(ln):
                    return True
            elif code.endswith("{"):  # the line that opens the block, and the comment lines directly above it
                if self.has_matching(ln):
                    return True
                ln -= 1
                while ln >= 1 and self.code_lines[ln - 1].strip() == "" and ln in self.comment_lines:
                    if self.has_matching(ln):
                        return True
                    ln -= 1
                break
            elif code.endswith("}") or not code.endswith((";", ",")) or not looks_like_decl(code):
                break
            elif self.has_matching(ln) and PAD_DECL.search(code):
                return True
            ln -= 1
        fn = self.st.block_of[first_tok]
        while fn is not None and self.st.kind.get(fn) != "func":
            fn = self.st.parent.get(fn)
        if fn is None:
            return False
        own = re.compile(r"\b%s\b" % re.escape(name))
        body = range(self.line(toks[fn].pos), self.line(toks[self.st.close_of.get(fn, len(toks) - 1)].pos) + 1)
        if any("matching:" in c and own.search(c) for ln in body for c in self.comment_lines.get(ln, [])):
            return True
        head = self.params_open(fn)
        while head > 0 and (toks[head - 1].kind == "id" or toks[head - 1].text == "*"):
            head -= 1
        words = re.compile(r"(?i)\b(pads?|unused|dummy|%s)\b" % re.escape(name))
        ln = self.line(toks[head].pos) - 1
        while ln >= 1 and self.code_lines[ln - 1].strip() == "" and ln in self.comment_lines:
            if any("matching:" in c and words.search(c) for c in self.comment_lines[ln]):
                return True
            ln -= 1
        return False


PAD_DECL = re.compile(r"(?i)\b(pad|unused|dummy)\w*\s*(\[[^\]]*\]\s*)*[;,]")
DECL_LINE = re.compile(r"^(?:(?:static|register|volatile|const|unsigned|signed|struct|union|enum)\s+)*"
                       r"[A-Za-z_]\w*(?:\s+[A-Za-z_]\w*)*[\s*]+[A-Za-z_*(][\w\s,*\[\]()=.+\-]*[;,]$")


def looks_like_decl(code):
    first = re.match(r"\w+", code)
    return bool(first) and first.group(0) not in KEYWORDS and DECL_LINE.match(code) is not None


def file_sites(path, rel, values):
    """Return [(class, line, where)] for the file (Source.sites): the sites of one read, or of a read for each
    version if the file has a version conditional, each site once."""
    text = path.read_text(encoding="latin-1")
    stripped = strip(text)
    joined = stripped[0].replace("\\\n", " ")  # a directive's continuation lines
    versioned = any(VERSION_TEST.match(m.group(1)) for m in re.finditer(r"^[ \t]*#[ \t]*(.*)$", joined, re.M))
    found = {}
    for version in sorted(set(values.values())) if versioned else (None,):
        for cls, ln, key, where in Source(rel, text, stripped, version, values).sites():
            found.setdefault((cls, key), (ln, where))
    return [(cls, ln, where) for (cls, _), (ln, where) in found.items()]


def scan(code_dir):
    """Return [(class, path relative to code_dir, line, where)] (Source.sites)."""
    values = version_values(code_dir)
    sites = []
    for top in ("src", "include"):
        for path in sorted((code_dir / top).rglob("*")):
            if path.is_symlink():
                sys.exit(f"FAIL: {path} is a symbolic link; the code tree must have regular files only.")
            if path.suffix not in (".c", ".h"):
                continue
            rel = path.relative_to(code_dir).as_posix()
            if path.is_file() and not rel.startswith(SKIPPED):
                sites += [(cls, rel, ln, where) for cls, ln, where in file_sites(path, rel, values)]
    return sites


ALLOW_CLASSES = ("raw_offset", "byte_pun", "cast_view")


def read_allow(path):
    """The rows of an allow-list file, as a list of keys (file, function, class, access)."""
    rows = []
    path = Path(path)
    if not path.exists():
        return rows
    for number, line in enumerate(path.read_text().splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        fields = line.split("\t")
        if len(fields) != 5 or not all(f.strip() for f in fields) or fields[2] not in ALLOW_CLASSES:
            sys.exit(f"FAIL: {path}:{number}: expected 'FILE<tab>FUNCTION<tab>CLASS<tab>ACCESS<tab>REASON' with CLASS "
                     f"one of {', '.join(ALLOW_CLASSES)}, found {line!r}.")
        rows.append(tuple(fields[:4]))
    return rows


def describe(key):
    return f"{key[0]}, {key[1]}, {key[2]} `{key[3]}`"


def renamed_identifier(old, new):
    """If the access texts old and new differ in exactly one token, and both tokens are identifiers, return
    (the old identifier, the new one); else None."""
    a, b = tokenize(old), tokenize(new)
    diff = [(x, y) for x, y in zip(a, b) if x.text != y.text]
    if len(a) != len(b) or len(diff) != 1 or diff[0][0].kind != "id" or diff[0][1].kind != "id":
        return None
    return diff[0][0].text, diff[0][1].text


def same_site(old, new, appears, exists, in_base, base_exists):
    """May the new row `new` take the place of the base row `old`, whose site is gone? Both have the same class,
    and (i) the same access, in a file that replaces the old one (a move), in a function that replaces the old
    one (a rename), or both, or (ii) the same file and function, with an access that differs in one identifier
    (the rename of a global). Each replacement is one: the old file, function or identifier is no longer in the
    code tree, and the new one was not in the base branch's tree. A site outside any function (`-`) is never
    renamed. appears(name) and exists(path) tell what the code tree has, in_base(name) and base_exists(path)
    what the base's tree had."""
    if old[2] != new[2]:
        return False
    if old[3] == new[3]:
        moved = old[0] != new[0] and not exists(old[0]) and not base_exists(new[0])
        renamed = (old[1] != new[1] and "-" not in (old[1], new[1]) and not appears(old[1].split()[-1])
                   and not in_base(new[1].split()[-1]))  # the NAME of `#define NAME`
        return old[:2] != new[:2] and (old[0] == new[0] or moved) and (old[1] == new[1] or renamed)
    if old[:2] != new[:2]:
        return False
    names = renamed_identifier(old[3], new[3])
    return names is not None and not appears(names[0]) and not in_base(names[1])


def allow(sites, base_rows, own_rows, appears=lambda name: True, exists=lambda path: True,
          in_base=lambda name: True, base_exists=lambda path: True):
    """Apply the allow-list (module docstring, "The allow-list"). base_rows are the rows that CI trusts (the
    base branch's list), own_rows the change's own; appears, exists, in_base and base_exists tell what the code
    tree and the base branch's tree have (same_site).
    Return (counted sites, allowed sites, failures, notes)."""
    found = {}
    for site in sites:
        cls, rel, _, where = site
        if where is not None:
            found.setdefault((rel, where[0], cls, where[1]), []).append(site)
    base, own = Counter(base_rows), Counter(own_rows)
    allowed, failures, notes, new, gone = [], [], [], [], []
    for key in sorted(set(base) | set(own)):
        at = sorted(found.get(key, []), key=lambda site: site[2])
        n, b, o = len(at), base[key], own[key]
        allowed += at[:min(b, n)]
        gone += [key] * max(0, b - max(n, o))  # base rows that the change removes with their sites
        if o > n:
            failures.append(f"tools/devicecheck_allow.tsv: {o} row(s) for {describe(key)}, which has {n} site(s). "
                            "Remove the rows of sites that are gone, in the change that removes them.")
        if b > o and n > o:
            failures.append(f"tools/devicecheck_allow.tsv: this change removes rows for {describe(key)}, whose site "
                            "is still there. A row goes only with its site.")
        if o > b and n > b:
            new += [(key, site) for site in at[b:min(o, n)]]
    paired = []
    for key, site in new:
        old = next((g for g in gone if same_site(g, key, appears, exists, in_base, base_exists)), None)
        if old is not None:
            gone.remove(old)  # each base row takes one new row
            allowed.append(site)
            paired.append((key, site))
            notes.append(f"NOTE: tools/devicecheck_allow.tsv: the new row for {describe(key)} takes the place of the "
                         f"row for {describe(old)}, whose site is gone (a move or a rename). The reviewer checks that "
                         "it is the same site.")
        else:
            notes.append(f"NOTE: tools/devicecheck_allow.tsv: this change adds a row for {describe(key)}. A new row "
                         "changes the gate and needs the owner's approval. CI reads the base branch's list, so the "
                         "site counts until the row is merged (CONTRIBUTING.md, \"Matching devices\").")
    # A real move or rename takes all the sites of its access along. If a site of the same file, class and access is
    # still counted, the pairing may have given a new site the row of one that stays: count the paired site too.
    allowed_ids = {id(site) for site in allowed}
    counted = {(s[1], s[0], s[3][1]) for s in sites if id(s) not in allowed_ids and s[3] is not None}
    for key, site in paired:
        if (key[0], key[2], key[3]) in counted:
            allowed = [a for a in allowed if a is not site]
            failures.append(f"tools/devicecheck_allow.tsv: the new row for {describe(key)} is paired with a gone row, "
                            "but a site of the same class and access in its file is still counted.")
    allowed_ids = {id(site) for site in allowed}
    return [s for s in sites if id(s) not in allowed_ids], allowed, failures, notes


def tree_words(code_dir):
    """Every word (identifier) of the files that scan reads, comments too."""
    words = set()
    for top in ("src", "include"):
        for path in (code_dir / top).rglob("*"):
            rel = path.relative_to(code_dir).as_posix()
            if path.suffix in (".c", ".h") and path.is_file() and not rel.startswith(SKIPPED):
                words.update(re.findall(r"[A-Za-z_]\w*", path.read_text(encoding="latin-1")))
    return words


def read_limits(path):
    limits = {}
    for number, line in enumerate(Path(path).read_text().splitlines(), 1):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        fields = line.split()
        if len(fields) != 2 or not fields[1].isdigit():
            sys.exit(f"FAIL: {path}:{number}: expected 'CLASS COUNT', found {line!r}.")
        limits[fields[0]] = int(fields[1])
    return limits


def main():
    tools = Path(__file__).resolve().parent
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("code_dir", nargs="?", default=str(tools.parent / "conker"))
    ap.add_argument("limit_file", nargs="?", default=str(tools / "devices_max.txt"))
    ap.add_argument("--base", help="the base branch's limit file (CI); default: LIMIT_FILE")
    ap.add_argument("--allow", metavar="ALLOW_FILE",
                    help="the change's own allow-list; default: tools/devicecheck_allow.tsv next to CODE_DIR")
    ap.add_argument("--allow-base", metavar="BASE_ALLOW_FILE",
                    help="the allow-list that exempts sites; default: devicecheck_allow.tsv next to this script")
    ap.add_argument("--base-tree", metavar="BASE_CODE_DIR",
                    help="the base branch's code tree (the allow-list's renames); default: conker/ next to tools/")
    ap.add_argument("--list", nargs="?", const="all", metavar="CLASS", help="print the sites of CLASS or of all")
    args = ap.parse_args()
    if args.list and args.list != "all" and args.list not in CLASSES:
        sys.exit(f"unknown class {args.list}; the classes are: {', '.join(CLASSES)}")
    code_dir = Path(args.code_dir)
    base_rows = read_allow(args.allow_base or tools / "devicecheck_allow.tsv")
    own_rows = read_allow(args.allow or code_dir.resolve().parent / "tools" / "devicecheck_allow.tsv")
    words = {}  # read only when a new row may replace a gone one

    def word_in(tree):
        def appears(name):
            if tree not in words:
                words[tree] = tree_words(tree)
            return name in words[tree]
        return appears

    base_tree = Path(args.base_tree) if args.base_tree else tools.parent / "conker"
    sites, allowed, failures, notes = allow(scan(code_dir), base_rows, own_rows, word_in(code_dir),
                                            lambda path: (code_dir / path).exists(), word_in(base_tree),
                                            lambda path: (base_tree / path).exists())
    if args.list:
        marked = [(s, "") for s in sites] + [(s, " (allowed: tools/devicecheck_allow.tsv)") for s in allowed]
        for (cls, rel, ln, _), mark in sorted(marked, key=lambda m: (CLASSES.index(m[0][0]), m[0][1], m[0][2])):
            if args.list in ("all", cls):
                sdk = " (SDK)" if rel.startswith(SDK_PATHS) else ""
                print(f"{code_dir.resolve().name}/{rel}:{ln}: {cls}{sdk}{mark}")
        return
    for note in notes:
        print(note)
    counts = {c: 0 for c in CLASSES}
    sdk = {c: 0 for c in CLASSES}
    for cls, rel, _, _ in sites:
        counts[cls] += 1
        sdk[cls] += rel.startswith(SDK_PATHS)
    own = read_limits(args.limit_file)
    base = read_limits(args.base) if args.base else own
    failures += [f"{name}: tools/devices_max.txt in this change names a class that does not exist."
                 for name in own if name not in CLASSES]
    removed = any(cls in base and counts[cls] < base[cls] for cls in CLASSES)
    for cls in CLASSES:
        n, limit = counts[cls], base.get(cls)
        print(f"{cls:18} {n:5}  (limit {'none' if limit is None else limit}; {sdk[cls]} in SDK code)")
        if limit is None:
            failures.append(f"{cls}: the limit file has no limit for this class.")
        elif n > limit:
            failures.append(f"{cls}: {n - limit} above the limit {limit}. Remove the new device, or raise the "
                            "limit in a pull request of its own first (CONTRIBUTING.md, \"Matching devices\").")
        elif n < limit and own.get(cls) != n:
            failures.append(f"{cls}: {limit - n} below the limit {limit}. Lower {cls} to {n} in "
                            "tools/devices_max.txt in this change.")
        mine = own.get(cls)
        if limit is not None and mine is None:
            failures.append(f"{cls}: tools/devices_max.txt in this change has no limit for this class.")
        elif mine is not None and mine < n:
            failures.append(f"{cls}: tools/devices_max.txt in this change sets {mine}, below the count {n}.")
        elif limit is not None and mine is not None and mine > limit:
            if removed:
                failures.append(f"{cls}: this change removes devices and also raises the limit to {mine}. "
                                "Raising a limit must be a pull request of its own.")
            else:
                print(f"NOTE: {cls}: this change raises the limit from {limit} to {mine}. That is allowed only "
                      "in a pull request that changes nothing else (CONTRIBUTING.md, \"Matching devices\").")
    if failures:
        sys.exit("FAIL:\n  " + "\n  ".join(failures))


if __name__ == "__main__":
    main()
