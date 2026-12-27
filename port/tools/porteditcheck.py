#!/usr/bin/env python3
"""Check that every change to game source is a counted port edit and that each count meets its limit.

    porteditcheck.py [--limits FILE] [--manifest MANIFEST] [--base-ref BRANCH] [--source-base REF] [--list]

A port edit is a change in the game source that exists only for the native port (port/GLOSSARY.md). The
game source is every file under conker/src, conker/include and conker/lib (ultralib's headers too).

The only allowed form of a port edit is one of these, with a comment that starts with `port:` and gives a
reason, on the opening line or on the line just above it:

    /* port: the host has no PI; read the ROM file instead */
    #ifdef NATIVE_PORT              (or #ifndef NATIVE_PORT)
    ...
    #else                           (optional)
    ...
    #endif

The row guard catches careless mistakes. Reviewers look for deliberate evasion.
Each site keeps its row at the merge base with BRANCH. The guard matches sites by file and original
text with whitespace collapsed. It uses the #else body of #ifdef or the first body of #ifndef.
For #ifdef without #else, it uses the only body. It matches duplicates by count in each row.
It matches remaining sites by text across files so that moves and renames keep the same rule.
A change to the original text counts as a removal and a new site.

For a new site, a comment that starts with `port: phase 6` on the opening line selects `phase6_edits`
for the 64-bit build. All other sites count in `port_edits`, even if the line above has the phase 6
marker. Comments directly above or inside a
phase 6 site must omit `STALE` in any case and cite only questions in PHASE6_QUESTIONS.
This includes trailing comments on the preceding line. --list prints each marker's row.

The tree. The check reads every file of the game source that git tracks or does not ignore. Comments and string
literals are not code, and continued lines are joined as the preprocessor joins them (with no space). A site is an `#ifdef NATIVE_PORT` or
`#ifndef NATIVE_PORT`, written on one line, up to its `#endif`. The check fails on:
- a site without a `port:` comment with a reason,
- NATIVE_PORT in any other place: another spelling (`#if NATIVE_PORT`, `#if defined(NATIVE_PORT)`, a
  continued line, a token pasted from parts that the check cannot see is caught by the change part),
  `#elif`, `#define`, `#undef`, code, or a file that is not C,
- `#elif` in a site; `#undef` in a site; `#define` in a site, except a redefined macro (below);
  `#include` or `#include_next` in a site (a header can define any number of macros); `#pragma` or
  `_Pragma` in a site (a pragma such as `GCC diagnostic` acts on the rest of the file),
- a conditional in a site that tests a macro name that no conditional of the base's game source tests,
- in a file with a port edit, a conditional that a line continuation or a block comment cuts (port_edit_faults of
  tools/devicecheck.py). The compiler reads it, but the tools of the decompilation cannot.
- a byte order mark, a NUL, a lone carriage return or a trigraph in any file (AMBIGUOUS).
- a source file, a header or a symbolic link that git ignores (a compiler can read it in the place of a tracked one).

Redefined macros (port/docs/questions.md, question 45). A site may hold
`#define NAME` on its NATIVE_PORT side only when all of these are true:
- the other side of the same site holds `#define NAME` with the same parameter list,
- that other definition is one of the base file's definitions of NAME, unchanged (whitespace aside),
- no `#if`, `#ifdef`, `#ifndef` or `#elif` of the base's game source tests NAME,
- the #define lines are directly inside the site (not in a conditional within it), one for each side,
- the site stands where the base defined NAME: its other side is the base's definition lines, unchanged,
  and the lines just before and after the site are the base's lines around that definition,
- the file holds no other #define of NAME, and no other site of the game source redefines NAME,
- the port side's body holds none of BODY_DENY: `_Pragma`, `__pragma`, `asm`, `__asm__`, `__attribute__`,
  and no `#` or `##` operator, which could build one.
The output lists each redefined macro with its uses in the game source, file by file (and so does --list),
so a reader sees the reach of the one counted edit. It follows wrappers: a macro whose body names NAME is
listed with its own uses, to any depth. #define and #undef lines are not uses. A use that token pasting
builds (`CAT(GFX_, OPCODE)`) is not found.

The change. It has two forms. If git cannot give a base commit, the check fails in both.

With a source base: a branch or commit whose game source has no port edits. --source-base REF names it. A clone with a
remote with the name `private` has the default private/master. Against the merge base of HEAD and the source
base, with uncommitted and new files included:
- every changed line of the game source must lie in a site of the tree part (from its `port:` comment line
  to its `#endif`); a removed line counts at the place where it was removed,
- a new, deleted or renamed file of the game source fails,
- a changed path outside port/ and the game source fails, except the files of ROOT_TEXTS and SITE_READERS. The files of
  SITE_READERS have their own rule (below).
So a conditional on any other macro, a changed declaration or a `#pragma` fails as an uncounted change.

Without one: the published repository. There the decompilation and the port share one branch, so after the port's first
commit no commit has the current game source without port edits. A recorded commit would be out of date after the
next change of the decompilation. So the check makes that source itself (original_text): it replaces each site by its
original side (the #else body of #ifdef, the first body of #ifndef) and leaves out the site's comment. It does this for
the tree under check and for the limit base (--base-ref), and compares the two. Blank lines and spaces at the end of a
line do not count, except after a line that ends with a backslash, where they end a macro. The same text takes
the place of the source base in the rules above for conditionals and redefined macros. If the two differ, the change
also changes the decompilation. That passes in two cases only, and the output names the files:
- the change leaves port/ and every port edit as they are, at the same place between the same lines of original text
  (moved_sites): a change of the decompilation alone. The matching build proves it (CONTRIBUTING.md), not this check,
- a commit of the change has the trailer line `Decompilation-Change: REASON` (three words or more), for a change that
  must touch both at once, for example a new name for a function that a file of port/ calls. If the check reads the last
  published commit (port/tools/portbase.py), its trailer gives no reason for files that git does not track yet.
In both cases the matching build must see all of the change. So a new or changed part of the original text that only
another compiler can read fails, also with the trailer (host_parts): a conditional that tests a name outside SAME_NAMES
or calculates, with all that it holds, a pragma other than GLOBAL_ASM, and a symbolic link. An include guard passes.
Everything else fails: a change for the port must be inside a site. The limit base is never the tree under check
itself (port/tools/portbase.py), so the comparison is never one of a tree with itself.

The tools that read port edits. SITE_READERS names nine files outside port/: tools of the matching build and of its
progress figures that must know the form of a port edit, and their tests. In both forms, a change of one of them against the limit base (--base-ref) needs a
commit after that base with the trailer line `Decompilation-Change: REASON`. The output names the changed files.

The header overlay. port/include comes first on the game's include path (port/docs/building.md, "The header
overlay"), so a file there can replace any game or SDK header. MANIFEST (default port/overlay.tsv) names
every file of the overlay, one row `HEADER<TAB>KIND<TAB>REASON`: the path under port/include, `replaces`
or `adds`, and why. The check fails on:
- a file under port/include that has no row, and a row that has no file,
- a row whose KIND is wrong: a file replaces a header when a file with the same path exists in a
  directory of the game's include path (the -I flags of conker/Makefile and conker/ultralib.mk, as
  port/tools/census.py reads them),
- a row without a reason, and a file named twice.

Layout headers (port/CONTRIBUTING.md, "Layout headers"). A `-include` flag of port/gamebuild.tsv
forces a header into a game file. A forced header that resolves under port/include is a layout header. It
counts, and it may only re-declare variables of the game file that it is forced into, with attributes that keep
or place them. The check fails on:
- a `-imacros` flag, a forced header path that is absolute or holds `..`, a forced header that is neither under port/include nor on the game's include path, and a
  layout header that a `*` row forces into every game file,
- in a layout header: a `#define` (a macro), `#pragma` or `_Pragma`, any other directive except `#include`, an
  `#include` of a header that is not a game or SDK header, `asm`, `typedef`, a body (`{`: a function
  definition or a type definition), an initializer (`=`), a function declaration, an attribute other than
  `used`, `section` and `aligned`, code after the last `;`, and a declaration that, with its attributes removed, is not token for token
  a file-scope declaration of each game file that the header is forced into (a change of type, or a variable
  that the file does not declare). It may leave out the initializer of a file definition of one variable; the rest
  is still token for token,
- a section name that is not one string literal matching `port_[a-z0-9_]+`, or that no linker script of the
  build places (`*(NAME)`): so `.text`, `.rodata` and `.init_array` fail. A script counts only if a
  `target_link_options` call of port/CMakeLists.txt passes it, and a pattern only inside an output section
  `.port_[a-z0-9_]+` (no type but NOLOAD, only input patterns) that no other pattern of the scripts can take
  first, so `/DISCARD/`, `.init_array` and `.text` place nothing,
- a declaration that the port's build of the game file does not compile. The check reads the game file's
  `#if` lines as the port builds it (VERSION_US, NATIVE_PORT, and the file's own `#define` lines before them).
  A declaration counts only in a branch that the build compiles. A condition that names any other macro has no
  known value, so no branch of it counts.

The options of port/gamebuild.tsv (GAMEBUILD_ALLOWED). Each row's options must be in the allowed list: the
`GLOBAL_ASM` define of the `*` row, `-include` of a port header under port/ for a named game file (a layout
header), and the two forced game headers of tune.c and levelsprites.c, which predate the rule. Any other option
fails, so `-D`, `-U`, `-imacros`, `-Wp,-include,...` and `-Xpreprocessor` fail. The check prints each row's
options with the reason of its allowed form.

FILE (default port/portedits_max.txt) sets a separate limit for each kind of edit. The file can omit
`phase6_edits` only when there are no phase 6 sites and the base count and limit are zero.
The `overlay_replaces` row counts overlay files that replace a game or SDK header.
The `layout_headers` row counts layout headers.

Each row is `KEY LIMIT` or `KEY LIMIT pending=N`. The count plus pending must equal the limit
(port/tools/ratchet.py). The check also applies this rule at the merge base with BRANCH (the default comes from
port/tools/portbase.py). If the base lacks a `phase6_edits` or `layout_headers` row, the check uses the count
at the base as that limit, with zero pending.
"""
import argparse
import bisect
import difflib
import fnmatch
import os
import re
import shlex
import subprocess
import sys
from collections import Counter, defaultdict
from pathlib import Path
from typing import NamedTuple

sys.path.insert(0, str(Path(__file__).resolve().parent))
import portbase  # noqa: E402
import ratchet  # noqa: E402

sys.path.append(str(Path(__file__).resolve().parents[2] / "tools"))
import devicecheck  # noqa: E402

PORT = Path(__file__).resolve().parent.parent
REPO = PORT.parent
OVERLAY = PORT / "include"
MANIFEST = PORT / "overlay.tsv"
GAMEBUILD = PORT / "gamebuild.tsv"
CONKER = REPO / "conker"
KINDS = ("replaces", "adds")
GAME_SOURCE = ("conker/src", "conker/include", "conker/lib")
SOURCE_BASE = "private/master"  # in a clone with a remote with the name `private`
# The texts outside port/ that also describe the port or that README.md needs.
ROOT_TEXTS = ("LICENSE", "README.md", "THIRD_PARTY.md", "docs/decompilation.md")
# The tools of the decompilation that must know the form of a port edit, and their tests. They guard the match of the ROMs.
SITE_READERS = ("tools/devicecheck.py", "tools/progress.py", "tools/test_devicecheck.py", "tools/test_listcheck.py",
                "tools/unmatched.py", "viewer/scripts/gen.ts", "viewer/scripts/versioncond.ts", "viewer/test/gen.test.ts",
                "viewer/test/versioncond.test.ts")
DECOMPILATION_CHANGE = "Decompilation-Change"
# The names that a conditional of the decompilation may test: they have the same value in the matching build and in the
# port's build. A name that ends with _H or _H_ is an include guard, if the next directive defines it.
SAME_NAMES = r"VERSION(?:_\w+)?|BUILD_VERSION|_LANGUAGE_C|_LANGUAGE_C_PLUS_PLUS|_LANGUAGE_ASSEMBLY|_FINALROM|F3DEX_GBI_2"
SAME_TEST = re.compile(rf"(?:\s|\b(?:{SAME_NAMES}|defined|\d{{1,4}})\b|&&|\|\||[=!<>]=|[()<>!])+")
GUARD = re.compile(r"(?!PORT)\w+_H_*")
# Text that compilers, git and this check do not read in the same way: it can hide a directive or move the line numbers.
AMBIGUOUS = re.compile("\ufeff|\0|\r(?!\n)|" + r"\?\?[=/'()!<>-]")
C_SUFFIXES = (".c", ".h", ".inc", ".inl")
BUILD_OUTPUT = (".o", ".obj", ".a", ".so", ".elf")
WORD = re.compile(r"\bNATIVE_PORT\b")
OPEN = re.compile(r"^\s*#\s*(ifdef|ifndef)\s+NATIVE_PORT\s*$")
DIRECTIVE = re.compile(r"^\s*(?:#|%:)\s*(\w+)(.*)$")  # `%:` is the digraph of `#`
REASON = re.compile(r"^port:\s*\S.{2,}", re.S)
PHASE6 = re.compile(r"^port: phase 6\b")
# Only these numbered questions apply to phase 6 edits (port/docs/questions.md). A new number needs the approval of the
# maintainer. 49: views re-padded by the real offset, literal sizes and offsets, callback parameter classes. 51: a
# runtime-view slot. 52: more four-byte slot forms. 53: library 64-bit portability. 54: a literal offset in a redefined
# macro, a byte-view rewrite. 81: a missing return value.
PHASE6_QUESTIONS = {7, 32, 33, 34, 49, 51, 52, 53, 54, 81}
SITE_REFERENCE = re.compile(r"STALE|(?:\b(?:questions?|Q)\s*#?|#)\s*\d+\b"
                            r"(?:\s*(?:,\s*(?:and\b|&)?|and\b|&)\s*#?\s*\d+\b(?!-\w))*", re.I)
CONDITIONAL_NAMES = re.compile(r"\b(?!defined\b)([A-Za-z_]\w*)\b")


def split_source(text):
    """(code, comments): code is text with comments and the insides of literals blanked (newlines kept);
    comments is a list of (first line, last line, text), lines counted from 1."""
    code, comments = [], []
    i, n, line = 0, len(text), 1
    while i < n:
        c = text[i]
        if text.startswith("/*", i) or text.startswith("//", i):
            block = text[i + 1] == "*"
            end = text.find("*/", i + 2) if block else text.find("\n", i)
            end = n if end < 0 else end + (2 if block else 0)
            body = text[i:end]
            comments.append((line, line + body.count("\n"), body))
            code.append(re.sub(r"[^\n]", " ", body))
            line += body.count("\n")
            i = end
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            code.append(c + " " * (min(j, n) - i - 1) + (text[j] if j < n else ""))
            i = j + 1
        else:
            code.append(c)
            line += c == "\n"
            i += 1
    return "".join(code), comments


def comment_text(body):
    body = body[2:-2] if body.startswith("/*") else body[2:]
    return re.sub(r"^[\s*]+", "", body)


def phase5_reference(comments, code, opening, last):
    """Read the adjacent comment block above the directive and every comment through #endif."""
    lines = code.split("\n")
    start, bodies = opening, []
    for begin, end, body in reversed(comments):
        if begin > last:
            continue
        if end < start - 1:
            break
        if begin < opening and lines[begin - 1].strip():
            if end < opening - 1:
                break
            # Include trailing comments directly above the site, but stop at that line of code.
            start = opening
        else:
            start = min(start, begin)
        bodies.append(re.sub(r"\n[ \t]*\*?", " ", comment_text(body)))
    for match in SITE_REFERENCE.finditer(" ".join(reversed(bodies))):
        reference = match.group()
        numbers = re.findall(r"\d+", reference)
        if reference.lower() == "stale" or any(int(n) not in PHASE6_QUESTIONS for n in numbers):
            return reference
    return None


def logical_lines(code):
    """(first line, last line, text) for each logical line: continued lines joined with no space."""
    lines = code.split("\n")
    out, i = [], 0
    while i < len(lines):
        first, text = i, lines[i]
        while text.endswith("\\") and i + 1 < len(lines):
            i += 1
            text = text[:-1] + lines[i]
        out.append((first + 1, i + 1, text))
        i += 1
    return out


def tested_names(condition):
    return set(CONDITIONAL_NAMES.findall(condition))


MACRO = re.compile(r"^\s+(\w+)(\([^)]*\))?(.*)$")


def normal_macro(m):
    """(parameter list, body) of a MACRO match, with the whitespace normalized."""
    return re.sub(r"\s+", "", m.group(2) or ""), " ".join(m.group(3).split())


# Tokens that a redefined body must not hold: they would carry a pragma, inline asm or an attribute into
# every file that uses the macro. `#` and `##` could build one.
BODY_DENY = re.compile(r"\b(_Pragma|__pragma|asm|__asm|__asm__|__attribute|__attribute__)\b|#")


def define_spans(text, name):
    """(first line, last line, (parameter list, body)) of each #define of name in a C text."""
    out = []
    for first, last, logical in logical_lines(split_source(text)[0]):
        m = DIRECTIVE.match(logical)
        if m and m.group(1) == "define" and (d := MACRO.match(m.group(2))) and d.group(1) == name:
            out.append((first, last, normal_macro(d)))
    return out


def in_place(lines, base_lines, site, other_side, base_span):
    """True if the site stands where the base definition was: its non-port side is the base's definition
    lines, and the lines just before and after the site are the lines around the base definition."""
    line = lambda ls, n: ls[n - 1].rstrip() if 1 <= n <= len(ls) else None
    start, end = site
    bfirst, blast = base_span
    side = [line(lines, n) for n in range(other_side[0], other_side[1] + 1)]
    return (side == [line(base_lines, n) for n in range(bfirst, blast + 1)]
            and line(lines, start - 1) == line(base_lines, bfirst - 1)
            and line(lines, end + 1) == line(base_lines, blast + 1))


def check_redefinitions(rel, entry, end, base_names, base_text, text):
    """(redefined names, failures) of a site's #define lines (see the docstring, "Redefined macros")."""
    names, failures = [], []
    sides = entry[5]
    for native in (True, False):
        for name, (line, params, body) in sides[native].items():
            other = sides[not native].get(name)
            why, base_span = None, None
            if other is not None and base_text is not None:
                base_span = next(((f, l) for f, l, d in define_spans(base_text, name) if d == (other[1], other[2])),
                                 None)
            if other is None:
                why = "the other side of the site does not keep a definition of it"
            elif other[1] != params:
                why = f"the parameter list {params or '(none)'} is not the base's {other[1] or '(none)'}"
            elif base_span is None:
                why = "the other side of the site is not the base file's definition, unchanged"
            elif base_names is None or name in base_names:
                why = "a conditional of the base's game source tests it" if base_names is not None else \
                    "the check has no base to compare with"
            elif native and (bad := BODY_DENY.search(body)):
                why = f"its body holds `{bad.group(0)}`, which a port edit must not hold"
            elif not in_place(text.split("\n"), base_text.split("\n"), (entry[1], end), entry[7][not native],
                              base_span):
                why = ("the site is not where the base defined it: its other side must be the base's definition "
                       "lines, unchanged, with the base's lines just before and after the site")
            elif len(define_spans(text, name)) != 2:
                why = "the file holds another #define of it outside the site"
            if why:
                if native or name not in sides[True]:  # report each pair once, from its port side
                    failures.append(f"{rel}:{line}: #define {name} in a port edit: {why}. A port edit may define a "
                                    "macro only to redefine one that the base defines at that place.")
            elif native:
                names.append((name, line))
    return names, failures


def original_text(text):
    """A C text without its port edits: each site is replaced by its original side, and its comment is left out. A text
    with no site stays as it is. (scan_file reports a site that has a wrong form.)"""
    if not WORD.search(text):
        return text
    code, comments = split_source(text)
    lines, code_lines, dropped, stack = text.split("\n"), code.split("\n"), set(), []
    for first, _, logical in logical_lines(code):
        m = DIRECTIVE.match(logical)
        name = m.group(1) if m else None
        if name in ("if", "ifdef", "ifndef"):
            opening = OPEN.match(logical)
            stack.append([first, opening.group(1) == "ifdef", None] if opening else None)
        elif name == "else" and stack and stack[-1]:
            stack[-1][2] = first
        elif name == "endif" and stack and (entry := stack.pop()):
            opening, ifdef, middle = entry
            port = range(opening, (middle or first) + 1) if ifdef else range(middle or first, first + 1)
            dropped.update(port, (opening, first))
            for begin, end, body in comments:
                if end != opening - 1 or not REASON.match(comment_text(body)):
                    continue
                for n, part in enumerate(body.split("\n"), begin):  # keep code that shares a line with the comment
                    if code_lines[n - 1].strip():
                        lines[n - 1] = lines[n - 1].replace(part, "", 1)
                    else:
                        dropped.add(n)
    return "\n".join(line for n, line in enumerate(lines, 1) if n not in dropped)


class Site(NamedTuple):
    rel: str
    start: int
    end: int
    opening: str
    redefined: list
    kind: str
    original: str


def scan_file(rel, text, base_names=None, base_text=None):
    """(sites, failures) of one C file. A site's first line includes a port comment on the line above.
    base_text: the file at the source base, for the redefined macros (None: no #define passes)."""
    code, comments = split_source(text)
    lines = text.split("\n")
    # stack: [limit key or None, site start, opening line, text, on the port side, {port side: {name: definition}}]
    sites, stack = [], []
    failures = [f"{rel}:{line}: {reason}. In a file with a port edit, each conditional is on one line of its own, with no "
                "part of a longer comment." for line, reason in devicecheck.port_edit_faults(text)]
    for first, last, logical in logical_lines(code):
        in_site = any(entry[0] for entry in stack)
        m = DIRECTIVE.match(logical)
        name, rest = (m.group(1), m.group(2)) if m else (None, "")
        if name in ("if", "ifdef", "ifndef"):
            if OPEN.match(logical) and first == last:
                reasons = [c for c in comments if (c[0] == first or c[1] == first - 1)
                           and REASON.match(comment_text(c[2]))]
                start = min([first] + [c[0] for c in reasons if c[1] == first - 1])
                if not reasons:
                    failures.append(f"{rel}:{first}: a port edit without a `port:` comment that gives a reason, "
                                    "on its line or the line above.")
                phase6 = any(begin == first and PHASE6.match(comment_text(body)) for begin, _, body in reasons)
                kind = "phase6_edits" if phase6 else "port_edits"
                # [6]: the #else line; [7]: {port side: (first line, last line) of that side}
                stack.append([kind, start, first, logical.strip(), m.group(1) == "ifdef", {True: {}, False: {}},
                              None, {}])
                continue
            if in_site and base_names is not None and tested_names(rest) - base_names - {"NATIVE_PORT"}:
                new = ", ".join(sorted(tested_names(rest) - base_names - {"NATIVE_PORT"}))
                failures.append(f"{rel}:{first}: a conditional in a port edit tests {new}, which no conditional of "
                                "the base's game source tests.")
            stack.append([None, first, first, logical.strip(), None, None, None, None])
        elif name == "elif" and stack and stack[-1][0]:
            failures.append(f"{rel}:{first}: #elif in a port edit. Only #else is allowed.")
        elif name == "else" and stack and stack[-1][0]:
            stack[-1][7][stack[-1][4]] = (stack[-1][2] + 1, first - 1)
            stack[-1][4] = not stack[-1][4]
            stack[-1][6] = first
        elif name == "endif" and stack:
            entry = stack.pop()
            if entry[0]:
                if entry[0] == "phase6_edits":
                    if bad := phase5_reference(comments, code, entry[2], last):
                        failures.append(f"{rel}:{entry[2]}: a phase 6 comment names {bad}, a phase 5 reference.")
                entry[7][entry[4]] = ((entry[6] or entry[2]) + 1, first - 1)
                names, more = check_redefinitions(rel, entry, last, base_names, base_text, text)
                failures += more
                # False is the original side. A port-only insertion has just the True side.
                sides = entry[7]
                begin, end = sides[False] if False in sides else sides[True]
                original = " ".join("\n".join(lines[begin - 1:end]).split())
                sites.append(Site(rel, entry[1], last, entry[3], names, entry[0], original))
            continue
        elif name == "define" and in_site and stack[-1][0] and (d := MACRO.match(rest)):
            side = stack[-1][5][stack[-1][4]]
            if d.group(1) in side:
                failures.append(f"{rel}:{first}: #define {d.group(1)} twice on one side of a port edit.")
            side[d.group(1)] = (first,) + normal_macro(d)
        elif name in ("define", "undef") and in_site:
            failures.append(f"{rel}:{first}: #{name} in a port edit. A port edit must not define macros, except to "
                            "redefine one that the base defines at that place (directly inside the site).")
        elif name in ("include", "include_next", "import") and in_site:
            failures.append(f"{rel}:{first}: #{name} in a port edit. A header can define any number of macros; "
                            "a port edit must not include one.")
        elif (name == "pragma" or re.search(r"\b_Pragma\b", logical)) and in_site:
            failures.append(f"{rel}:{first}: a pragma in a port edit. A pragma acts on the rest of the file.")
        if WORD.search(logical):
            what = f"`#{name}{rest.rstrip()}`" if name else "code"
            failures.append(f"{rel}:{first}: NATIVE_PORT in {what}. The only allowed forms are `#ifdef NATIVE_PORT` "
                            "and `#ifndef NATIVE_PORT` on one line.")
    for entry in stack:
        if entry[0]:
            failures.append(f"{rel}:{entry[2]}: a port edit with no #endif.")
    return sites, failures


def ignored_files(repo):
    """The names of the files under the game source that git ignores, without the outputs of a build that no compiler reads."""
    return {name for name in portbase.paths(repo, "ls-files", "-z", "--others", "--ignored", "--exclude-standard", "--",
                                            *GAME_SOURCE) if not name.endswith(BUILD_OUTPUT)}


def source_files(repo):
    """The files under the game source, in a fixed order: the tracked ones, the new ones and those of ignored_files."""
    names = set(portbase.paths(repo, "ls-files", "-z", "--cached", "--others", "--exclude-standard", "--", *GAME_SOURCE))
    names |= ignored_files(repo)
    return [path for path in (Path(repo) / name for top in GAME_SOURCE for name in sorted(
        name for name in names if name.startswith(top + "/"))) if path.is_file()]


def macro_uses(repo, names):
    """({name: {file: lines}}, {name: [(wrapper, file, line)]}) for names and, through them, every macro of
    the game source whose body names one of them (a wrapper, followed to any depth). A use is a code line
    that names the macro; #define and #undef lines are not uses (a wrapper's #define is listed as a wrapper)."""
    files, defines = {}, []
    for path in source_files(repo):
        if path.suffix in C_SUFFIXES:
            rel = path.relative_to(repo).as_posix()
            files[rel] = split_source(path.read_text(errors="replace"))[0].split("\n")
            for first, _, logical in logical_lines("\n".join(files[rel])):
                m = DIRECTIVE.match(logical)
                if m and m.group(1) == "define" and (d := MACRO.match(m.group(2))):
                    defines.append((d.group(1), rel, first, d.group(3)))
    wrappers, todo, known = {}, list(names), set(names)
    while todo:
        name = todo.pop()
        word = re.compile(rf"\b{re.escape(name)}\b")
        wrappers[name] = [(w, rel, line) for w, rel, line, body in defines if w != name and word.search(body)]
        for w, _, _ in wrappers[name]:
            if w not in known:
                known.add(w)
                todo.append(w)
    uses = {name: {} for name in known}
    words = {name: re.compile(rf"\b{re.escape(name)}\b") for name in known}
    for rel, lines in files.items():
        for line in lines:
            m = DIRECTIVE.match(line)
            if m and m.group(1) in ("define", "undef"):
                continue
            for name, word in words.items():
                if name in line and word.search(line):
                    uses[name][rel] = uses[name].get(rel, 0) + 1
    return uses, wrappers


def uses_report(repo, sites):
    """Lines that show the reach of each redefined macro: its uses in the game source, file by file, and the
    uses of each macro whose body names it."""
    redefined = [(site.rel, line, name) for site in sites for name, line in site.redefined]
    uses, wrappers = macro_uses(repo, sorted({name for _, _, name in redefined}))
    plural = lambda n, word: f"{n} {word}" + ("" if n == 1 else "s")
    out = []

    def reach(name, indent, seen):
        files = uses[name]
        out.extend(f"{indent}    {f}: {plural(n, 'line')}" for f, n in sorted(files.items()))
        for w, rel, line in sorted(wrappers.get(name, [])):
            if w in seen:
                continue
            wf = uses[w]
            out.append(f"{indent}  through macro {w} ({rel}:{line}), whose body names {name}: "
                       f"used on {plural(sum(wf.values()), 'line')}, in {plural(len(wf), 'file')}")
            reach(w, indent + "  ", seen | {w})

    for rel, line, name in redefined:
        files = uses[name]
        out.append(f"redefined macro {name} ({rel}:{line}): used on {plural(sum(files.values()), 'line')}, in "
                   f"{plural(len(files), 'file')}")
        reach(name, "", {name})
    return out


def scan(repo=REPO, base_names=None, base_commit=None):
    """(sites, failures) of the game source under repo. base_commit: the source base, whose files the redefined macros
    are compared with. ORIGINAL: they are compared with the file's own text without its port edits."""
    sites = []
    failures = [f"{name}: git ignores this file of the game source, so no change shows it, but a compiler can read it in the "
                "place of a tracked one. Remove it." for name in sorted(ignored_files(repo))
                if name.endswith((*C_SUFFIXES, ".s", ".S")) or (Path(repo) / name).is_symlink()]
    for path in source_files(repo):
        if path.is_symlink():
            continue
        rel = path.relative_to(repo).as_posix()
        text = path.read_text(errors="replace")
        whole = exact(path.read_bytes())
        if m := AMBIGUOUS.search(whole):
            failures.append(f"{rel}:{whole.count(chr(10), 0, m.start()) + 1}: a byte order mark, a NUL, a lone carriage "
                            "return or a trigraph. Compilers, git and this check do not read it in the same way.")
        if path.suffix in C_SUFFIXES:
            base_text = None
            if base_commit is ORIGINAL:
                base_text = original_text(text)
            elif base_commit and WORD.search(text):
                shown = subprocess.run(["git", "-C", str(repo), "show", f"{base_commit}:{rel}"],
                                       capture_output=True, text=True, errors="replace")
                base_text = shown.stdout if shown.returncode == 0 else None
            s, f = scan_file(rel, text, base_names, base_text)
            sites += s
            failures += f
        elif WORD.search(text):
            failures.append(f"{rel}: NATIVE_PORT in a file that is not C ({path.suffix or 'no suffix'}).")
    seen = {}
    for site in sites:
        for name, line in site.redefined:
            if name in seen:
                failures.append(f"{site.rel}:{line}: #define {name} in a second port edit (the first is {seen[name]}). "
                                "One site at most redefines a macro.")
            seen.setdefault(name, f"{site.rel}:{line}")
    return sites, failures


def git(repo, *args, codes=(0,), every_byte=False):
    """The output of git. every_byte: as exact() gives it, so a carriage return in a line does not end the line."""
    out = subprocess.run(["git", "-C", str(repo), *args], capture_output=True)
    if out.returncode not in codes:
        raise ratchet.BaseError(f"git {' '.join(args[:2])}: {out.stderr.decode(errors='replace').strip()}")
    return exact(out.stdout) if every_byte else re.sub("\r\n?", "\n", out.stdout.decode(errors="replace"))


def base_condition_names(repo, commit):
    """The macro names that the conditionals of the game source test at commit."""
    out = subprocess.run(["git", "-C", str(repo), "grep", "--no-color", "-h", "-E", r"^\s*#\s*(if|ifdef|ifndef|elif)\b", commit,
                          "--", *GAME_SOURCE], capture_output=True, text=True, errors="replace").stdout
    return {name for line in out.splitlines() for name in tested_names(line.split("#", 1)[1].split(None, 1)[-1])}


ORIGINAL = object()  # in place of the commit of a source base: the game source without its port edits


def game_files(repo):
    """{path: text} of the C files of the game source."""
    return {path.relative_to(repo).as_posix(): path.read_text(errors="replace") for path in source_files(repo)
            if path.suffix in C_SUFFIXES and not path.is_symlink()}


def original_condition_names(repo):
    """The macro names that the conditionals of the game source test, port edits left out (base_condition_names)."""
    line = re.compile(r"^\s*#\s*(?:if|ifdef|ifndef|elif)\b(.*)$", re.M)
    return {name for text in game_files(repo).values() for rest in line.findall(original_text(text))
            for name in tested_names(rest)}


def port_sides(text):
    """The text of each site, for the question whether a change touches a port edit."""
    lines = text.split("\n")
    return sorted("\n".join(lines[s.start - 1:s.end]) for s in scan_file("", text)[0])


def exact(data):
    """The text of a file, with every byte kept: carriage returns, and bytes that are not UTF-8."""
    return data.decode("utf-8", "surrogateescape")


def blob(repo, commit, path):
    """The exact text of a file at commit."""
    out = subprocess.run(["git", "-C", str(repo), "show", f"{commit}:{path}"], capture_output=True)
    if out.returncode:
        raise ratchet.BaseError(f"git show {commit[:10]}: {out.stderr.decode(errors='replace').strip()}")
    return exact(out.stdout)


def original_rows(text):
    """The lines of the original text without blank lines and spaces at the end. After a backslash both stay: there a
    blank line ends a macro, and a space after the backslash can end the continuation."""
    rows, continued = [], False
    for line in original_text(text).split("\n"):
        bare = line.rstrip()
        if bare.endswith("\\"):
            rows.append(line)
        elif bare or continued:
            rows.append(bare)
        continued = bare.endswith("\\")
    return rows


def moved_sites(before, now):
    """True if a port edit of the file has another place, or the line of original text next to it changed. The place is
    found in the original rows of both texts, so a change of the decompilation above a port edit does not move it."""
    def places(text):
        lines = text.split("\n")
        return [("\n".join(lines[s.start - 1:s.end]), len(original_rows("\n".join(lines[:s.start - 1]))) - 1,
                 len(original_rows("\n".join(lines[:s.end])))) for s in scan_file("", text)[0]]

    old, new = original_rows(before), original_rows(now)
    same = {-1: -1, len(old): len(new)}  # the row before the first one, and the row after the last one
    for a, b, size in difflib.SequenceMatcher(None, old, new, autojunk=False).get_matching_blocks():
        same.update(zip(range(a, a + size), range(b, b + size)))
    return [(text, same.get(above), same.get(below)) for text, above, below in places(before)] != places(now)


def host_parts(text):
    """{part: its first line} of an original text: each outermost conditional that only another compiler can read, from
    its #if to its #endif, and each pragma (the docstring, "Without one")."""
    code = split_source(text)[0]
    lines, parts, stack = text.split("\n"), Counter(), []
    logical = [(first, last, line, DIRECTIVE.match(line)) for first, last, line in logical_lines(code)]
    directives = [m for *_, m in logical if m]
    at = 0
    for first, last, line, m in logical:
        name, rest = (m.group(1), m.group(2).strip()) if m else (None, "")
        at += m is not None
        if name in ("if", "ifdef", "ifndef", "elif", "elifdef", "elifndef"):
            following = directives[at] if at < len(directives) else None
            guard = name == "ifndef" and GUARD.fullmatch(rest) and following and following.group(1) == "define" and \
                following.group(2).split()[:1] == [rest]
            same = guard or SAME_TEST.fullmatch(rest)
            if not name.startswith("el"):
                stack.append([first, True])
            if stack and not same:
                stack[-1][1] = False
        elif name == "endif" and stack:
            start, same = stack.pop()
            if not same and all(entry[1] for entry in stack):
                parts["\n".join(lines[start - 1:last])] += 1
        elif (name == "pragma" and not rest.startswith("GLOBAL_ASM")) or re.search(r"\b_Pragma\b", line):
            parts["\n".join(lines[first - 1:last])] += 1
    for start, same in stack:  # no #endif: a part that ends in another file
        if not same:
            parts["\n".join(lines[start - 1:])] += 1
    return parts


def reasons_after(repo, base):
    """The reasons that the trailers of the commits after the base give for a change of the decompilation."""
    log = git(repo, "log", "--no-show-signature", f"--format=%(trailers:key={DECOMPILATION_CHANGE},valueonly,unfold)",
              f"{base.commit}..HEAD")
    return [line.strip() for line in log.splitlines() if portbase.is_reason(line)]


def check_site_readers(repo, base):
    """(failures, notes) for the files of SITE_READERS that differ from the limit base. Both forms of the check use it."""
    tracked, new = ([path for _, path in side if path in SITE_READERS] for side in changed_paths(repo, base.commit, ":/"))
    reasons = reasons_after(repo, base) if tracked or new else []
    without = tracked + new if not reasons else new if base.published else []
    failures = [f"{path}: this file guards the match of the ROMs. If the change must be in this pull request, give a commit "
                f"the trailer line `{DECOMPILATION_CHANGE}: REASON`. The line of a commit before the base does not count."
                for path in sorted(set(without))]
    changed = sorted(set(tracked + new) - set(without))
    return failures, [f"NOTE: this change changes {len(changed)} tools of the matching build, with the reason: {reasons[0]}. "
                      f"A person must read them: {', '.join(changed)}"] if changed else []


def check_original(repo, base):
    """(failures, notes) of the form without a source base (the docstring, "Without one"). base: portbase.Base."""
    changed, new = changed_paths(repo, base.commit, ":/")
    if not (base.published and new):
        return compare_original(repo, base, changed + new, True)
    # The published change and the new files are two changes: an approval of the first is not one of the second.
    published = compare_original(repo, base, changed, True)
    own = compare_original(repo, base, new, False)
    return published[0] + own[0], published[1] + [n for n in own[1] if n not in published[1]]


def compare_original(repo, base, entries, trailers):
    """(failures, notes) for the changed paths. trailers: the commits after the base can give a reason."""
    different, port_changed, failures = [], [], []
    old_parts, new_parts, where = Counter(), Counter(), {}
    for kind, path in entries:
        if path.startswith("port/"):
            port_changed.append(path)
        if not path.startswith(tuple(top + "/" for top in GAME_SOURCE)):
            continue
        file = Path(base.top) / path
        if file.is_symlink():
            failures.append(f"{path}: a symbolic link in the game source.")
            continue
        before = blob(repo, base.commit, path) if kind != "A" else ""
        now = exact(file.read_bytes()) if kind != "D" else ""
        if not path.endswith((".s", ".S")):  # the port does not build the assembly of the game
            old_parts += host_parts(original_text(before))
            mine = host_parts(original_text(now))
            new_parts += mine
            where.update(dict.fromkeys(mine, path))
        if kind != "M" or not path.endswith(C_SUFFIXES):
            what = {"A": "a new file", "D": "a deleted file"}.get(kind, "a changed file")
            different.append(f"{path}: {what} of the game source")
            if WORD.search(before) or WORD.search(now):
                port_changed.append(path)
            continue
        rows = [original_rows(text) for text in (before, now)]
        if rows[0] != rows[1]:
            blocks = [b for b in difflib.SequenceMatcher(None, *rows, autojunk=False).get_opcodes() if b[0] != "equal"]
            first = blocks[0]
            line = (rows[1][first[3]:first[4]] or rows[0][first[1]:first[2]])[0].strip()
            different.append(f"{path}: changed outside a port edit in {len(blocks)} place{'s' * (len(blocks) > 1)} "
                             f"(the first: `{line[:80]}`)")
        if port_sides(before) != port_sides(now):
            port_changed.append(path)
        elif moved_sites(before, now):
            port_changed.append(f"{path}: a port edit moved, or the text next to it changed")
    for part in new_parts - old_parts:
        failures.append(f"{where[part]}: `{part.split(chr(10))[0].strip()[:80]}` is new or changed outside a port edit, and "
                        "the matching build cannot prove it. Only a counted `#ifdef NATIVE_PORT` site may hold text for the "
                        "port. A conditional of the decompilation tests VERSION and the other names of SAME_NAMES.")
    if not different:
        return failures, ["game source: no change of the decompilation"]
    reasons = reasons_after(repo, base) if trailers else []
    if port_changed and not reasons:
        return failures + [f"{d}. The change also touches the port ({port_changed[0]}). A change for the port must be inside a counted "
                "`#ifdef NATIVE_PORT` site. Put a change of the decompilation into a pull request of its own. If both "
                f"must change at once, give a commit the trailer line `{DECOMPILATION_CHANGE}: REASON`."
                for d in different], []
    why = f"with the reason: {reasons[0]}" if port_changed else "the port does not change"
    return failures, [f"NOTE: this change changes the decompilation, {why}. The matching build must prove it."] + \
        [f"  {d}" for d in different]


def changed_paths(repo, commit, where):
    """Two lists of (status letter, path): the tracked files that differ from commit, and the new files that git does
    not track and does not ignore."""
    fields = portbase.paths(repo, "diff", "-z", "--no-relative", "--no-renames", "--name-status", commit, "--", where)
    new = portbase.paths(repo, "ls-files", "-z", "--others", "--exclude-standard", "--full-name", "--", where)
    return [*zip(fields[::2], fields[1::2])], [("A", path) for path in new]


HUNK = re.compile(r"^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@")


def diff_hunks(repo, commit, paths):
    """Zero-context Git hunks by file, with one-based ranges on both sides of each change."""
    hunks, failures = {}, []
    if not paths:
        return hunks, failures

    def span(start, count):
        count = int(count or 1)
        first = int(start) + (count == 0)  # Git gives the line before an empty range
        return range(first, first + count)

    # Without -z git writes these names in quotes, so the lines below would not find the file.
    failures += [f"{ascii(path)}: a file name with a control character, a quote or a backslash." for path in paths
                 if re.search(r'[\x00-\x1f\x7f"\\]', path)]
    # Each option here takes the place of a setting that a user can have, so the lines below know the form of the output.
    diff = git(repo, "-c", "core.quotePath=false", "diff", "--no-ext-diff", "--no-textconv", "--no-relative", "--no-renames",
               "-U0", "--inter-hunk-context=0", "--no-color", "--src-prefix=a/", "--dst-prefix=b/", commit, "--", *paths,
               every_byte=True)
    path, left = None, [0, 0]  # left: the removed and added lines of the hunk that are still to come
    for line in diff.split("\n"):
        if any(left):  # text of a file, also if it looks like a header: git prints the added line `++ n;` as `+++ n;`
            side = "-+".find(line[:1]) if line else -1
            if side >= 0 and left[side]:
                left[side] -= 1
            elif not line.startswith("\\"):  # "\ No newline at end of file" belongs to the line above it
                failures.append(f"{path}: this check cannot read a hunk of git diff at {ascii(line)}.")
                path, left = None, [0, 0]
        elif line.startswith("+++ "):
            path = line[6:].rstrip("\t") if line.startswith("+++ b/") else None  # a tab follows a name with a space
            if path not in paths:
                failures.append(f"{ascii(line)}: a file that this check did not ask git for.")
                path = None
        elif line.startswith("Binary files"):
            failures.append(f"{line}: a binary change in the game source.")
        elif line.startswith("@@"):
            if (m := HUNK.match(line)) and path:
                hunks.setdefault(path, []).append((span(*m.group(1, 2)), span(*m.group(3, 4))))
                left = [int(m.group(n) or 1) for n in (2, 4)]
            else:
                failures.append(f"{path}: this check cannot read a hunk of git diff at {ascii(line)}.")
        elif line[:1] in ("+", "-", " ") and not line.startswith("--- "):
            failures.append(f"{path}: this check cannot read a hunk of git diff at {ascii(line)}: it has more lines than it says.")
    if any(left):
        failures.append(f"{path}: this check cannot read a hunk of git diff at its end.")
    for name in paths:  # git shows no hunk for a change of the file mode, and for nothing else
        file = Path(repo) / name
        if name not in hunks and not failures and (file.is_symlink() or exact(file.read_bytes()) != blob(repo, commit, name)):
            failures.append(f"{name}: changed, but git diff shows no line of the change.")
    return hunks, failures


def changes(repo, commit):
    """{path: [new-side line numbers]} of the changed game source, and failures for other changes."""
    failures, lines = [], {}
    for kind, path in sum(changed_paths(repo, commit, "."), []):
        if path.startswith("port/"):
            continue
        if not path.startswith(tuple(top + "/" for top in GAME_SOURCE)):
            if path not in ROOT_TEXTS + SITE_READERS:
                failures.append(f"{path}: changed outside port/ and the game source. The port changes only port/, "
                                f"counted port edits and {', '.join(ROOT_TEXTS + SITE_READERS)}.")
        elif kind != "M":
            failures.append(f"{path}: a {'new' if kind == 'A' else 'deleted' if kind == 'D' else 'changed'} file of "
                            "the game source. A port edit is a counted site in an existing file.")
        else:
            lines[path] = []
    hunks, more = diff_hunks(repo, commit, lines)
    for path, edits in hunks.items():
        for _, new in edits:
            # A removal falls between two lines and must be inside the same site.
            lines[path].extend(new or [new.start - 0.5])
    return lines, failures + more


def check_changes(repo, sites, source_base):
    """Failures for changes against the source base that no site covers."""
    commit = portbase.find(repo, source_base).commit
    lines, failures = changes(repo, commit)
    spans = {}
    for site in sites:
        spans.setdefault(site.rel, []).append((site.start, site.end))
    for path, numbers in lines.items():
        outside = [n for n in numbers if not any(s <= n <= e for s, e in spans.get(path, []))]
        if outside:
            where = ", ".join(str(int(n)) for n in outside[:5]) + (" ..." if len(outside) > 5 else "")
            failures.append(f"{path}: {len(outside)} changed lines outside a port edit (lines {where}). Every change "
                            "to the game source must be inside a counted `#ifdef NATIVE_PORT` site.")
    return failures, commit


def game_include_dirs():
    """The directories of the game's include path: every -I of the matching build (port/tools/census.py)."""
    import census
    game, ultra, _, extra = census.makefile_flags()
    flags = game + ultra + [f for more in extra.values() for f in more]
    return sorted({(census.CONKER / f[2:]).resolve() for f in flags if f.startswith("-I")})


def read_manifest(path):
    """{header: (kind, reason, line)} and failures for malformed rows."""
    rows, failures = {}, []
    if not Path(path).exists():
        return rows, [f"{path}: the overlay manifest does not exist."]
    for number, line in enumerate(Path(path).read_text().splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        fields = line.split("\t")
        where = f"{Path(path).name}:{number}"
        if len(fields) != 3:
            failures.append(f"{where}: expected HEADER<TAB>KIND<TAB>REASON.")
        elif fields[0] in rows:
            failures.append(f"{where}: {fields[0]} is named twice.")
        elif fields[1] not in KINDS:
            failures.append(f"{where}: the kind must be `replaces` or `adds`, not {fields[1]!r}.")
        elif len(fields[2].strip()) < 3:
            failures.append(f"{where}: {fields[0]} has no reason.")
        else:
            rows[fields[0]] = (fields[1], fields[2], number)
    return rows, failures


def check_overlay(overlay, manifest, include_dirs):
    """(number of overlay files that replace a game or SDK header, failures)."""
    rows, failures = read_manifest(manifest)
    files = sorted(p.relative_to(overlay).as_posix() for p in Path(overlay).rglob("*")
                   if p.is_file() or p.is_symlink()) if Path(overlay).is_dir() else []
    replaces = 0
    for rel in files:
        shadowed = [d for d in include_dirs if (Path(d) / rel).is_file()]
        kind = "replaces" if shadowed else "adds"
        replaces += kind == "replaces"
        header = Path(shadowed[0], rel) if shadowed else None
        if header and REPO in header.parents:
            header = header.relative_to(REPO)
        what = f"replaces {header}" if header else "replaces no game or SDK header"
        if rel not in rows:
            failures.append(f"port/include/{rel}: not in {Path(manifest).name}. Every file of the header overlay "
                            f"needs a row with its reason (it {what}).")
        elif rows[rel][0] != kind:
            failures.append(f"{Path(manifest).name}:{rows[rel][2]}: {rel} is listed as `{rows[rel][0]}`, but it "
                            f"{what}.")
    failures += [f"{Path(manifest).name}:{row[2]}: {rel} has no file under port/include. Remove the row."
                 for rel, row in rows.items() if rel not in files]
    return replaces, failures


def base_overlay_count(repo, commit, manifest):
    """The `replaces` rows of the manifest at commit, or None if the base has no manifest. The base's own check
    made sure that each kind there is right, so the rows give the base's overlay_replaces count."""
    top = Path(git(repo, "rev-parse", "--show-toplevel").strip()).resolve()
    rel = Path(manifest).resolve().relative_to(top).as_posix()
    shown = subprocess.run(["git", "-C", str(repo), "show", f"{commit}:{rel}"], capture_output=True, text=True)
    if shown.returncode != 0:
        return None
    return sum(1 for line in shown.stdout.splitlines()
               if not line.startswith("#") and line.split("\t")[1:2] == ["replaces"])


def site_counts(sites):
    counts = {"port_edits": 0, "phase6_edits": 0}
    for site in sites:
        counts[site.kind] += 1
    return counts


def base_sites(repo, commit):
    """The sites at the merge base with the port branch."""
    out = subprocess.run(["git", "-C", str(repo), "grep", "--no-color", "-z", "-l", "-w", "NATIVE_PORT", commit, "--", *GAME_SOURCE],
                         capture_output=True)
    if out.returncode not in (0, 1):
        raise ratchet.BaseError(f"git grep at {commit[:10]}: {out.stderr.decode(errors='replace').strip()}")
    sites = []
    for entry in filter(None, out.stdout.split(b"\0")):
        rel = os.fsdecode(entry).split(":", 1)[1]
        if rel.endswith(C_SUFFIXES):
            sites.extend(scan_file(rel, git(repo, "show", f"{commit}:{rel}"))[0])
    return sites


def check_site_kinds(previous, sites):
    """Match within each file first, then across files for moves and upstream renames.
    Consume matches in the same row first so that duplicate sites can change order."""
    failures = []
    for key in (lambda s: (s.rel, s.original, s.kind), lambda s: (s.rel, s.original),
                lambda s: (s.original, s.kind), lambda s: s.original):
        remaining = defaultdict(list)
        for old in previous:
            remaining[key(old)].append(old)
        unmatched = []
        for site in sites:
            matches = remaining.get(key(site))
            if not matches:
                unmatched.append(site)
                continue
            old = matches.pop()
            if old.kind != site.kind:
                failures.append(f"{site.rel}:{site.start}: this site changed from {old.kind} at "
                                f"{old.rel}:{old.start} in the base to {site.kind}. "
                                "An existing port edit must keep its row.")
        previous = [old for group in remaining.values() for old in group]
        sites = unmatched
    return failures


TOKEN = re.compile(r"[A-Za-z_]\w*|\d[\w.]*|\.\.\.|->|##|\S")
LAYOUT_ATTRIBUTES = ("used", "section", "aligned")
LAYOUT_DENY = {"asm": "inline asm (`asm`)", "__asm": "inline asm (`__asm`)", "__asm__": "inline asm (`__asm__`)",
               "_Pragma": "a pragma (`_Pragma`)", "__pragma": "a pragma (`__pragma`)",
               "typedef": "a type definition (`typedef`)"}
LAYOUT_RULE = "A layout header only re-declares variables of its game file (port/CONTRIBUTING.md, \"Layout headers\")."


def plain_path(path):
    """True if a header path is relative and has no `..`: it can resolve only inside an include directory."""
    return bool(path) and not Path(path).is_absolute() and ".." not in Path(path).parts


def forced_headers(text):
    """[(game file or *, flag, header)] of the -include and -imacros flags of port/gamebuild.tsv text."""
    out = []
    for line in text.splitlines():
        parts = line.split("\t")
        if not line.strip() or line.startswith("#") or len(parts) < 2:
            continue
        flags = shlex.split(parts[1])
        for i, flag in enumerate(flags):
            for name in ("-include", "--include", "-imacros", "--imacros"):
                if flag == name and i + 1 < len(flags):
                    out.append((parts[0], name.lstrip("-"), flags[i + 1]))
                elif flag.startswith(name) and flag != name and not flag.startswith(name + "_"):
                    out.append((parts[0], name.lstrip("-"), flag[len(name):].lstrip("=")))
    return out


def c_tokens(code):
    """(token, line) of C code whose comments and directives are blanked."""
    starts = [m.start() for m in re.finditer("\n", code)]
    return [(m.group(0), bisect.bisect_left(starts, m.start()) + 1) for m in TOKEN.finditer(code)]


def blank_directives(code):
    """(code with every directive blanked, [(first line, directive name, rest)])."""
    lines, directives = code.split("\n"), []
    for first, last, logical in logical_lines(code):
        if m := DIRECTIVE.match(logical):
            directives.append((first, m.group(1), m.group(2).strip()))
            for n in range(first - 1, last):
                lines[n] = ""
    return "\n".join(lines), directives


def strip_attributes(tokens):
    """(tokens without their __attribute__((...)) groups, [(attribute name, line)])."""
    out, names, i = [], [], 0
    while i < len(tokens):
        if tokens[i][0] in ("__attribute__", "__attribute") and i + 1 < len(tokens) and tokens[i + 1][0] == "(":
            depth, j, item = 0, i + 1, True
            while j < len(tokens):
                t = tokens[j][0]
                depth += t == "("
                depth -= t == ")"
                if depth == 0:
                    break
                if depth == 2 and item and re.match(r"[A-Za-z_]", t):
                    names.append((t.strip("_"), tokens[j][1]))
                item = (depth == 2 and t in ("(", ",")) or (item and depth < 2)
                j += 1
            i = j + 1
        else:
            out.append(tokens[i])
            i += 1
    return out, names


def statements(tokens):
    """The file-scope declarations of C tokens, each a token list, and the function bodies left out. A K&R
    definition's head and parameter declarations are left out too."""
    decls, cur, depth, body = [], [], 0, False
    for tok in tokens:
        t = tok[0]
        if depth == 0 and t == ";":
            decls.append(cur)
            cur = []
            continue
        if t == "{" and depth == 0:
            body = not cur or cur[-1][0] == ")"
            while not cur and decls:  # a K&R body: drop its parameter declarations, then its head
                if any(x[0] == ")" for x in decls.pop()[:-1]):
                    break
        depth += {"{": 1, "}": -1}.get(t, 0)
        if body:
            if depth == 0 and t == "}":
                cur, body = [], False
            continue
        cur.append(tok)
    return [d for d in decls if d]


# The macros of the port's build of the game (port/tools/gamebuild.py, port/CMakeLists.txt) that the game's
# #if lines test. A name that is neither here nor defined by the file itself has no known value.
PORT_MACROS = {"VERSION_ECTS": "1", "VERSION_DEBUG": "2", "VERSION_US": "3", "VERSION_EU": "4",
               "VERSION": "VERSION_US", "NATIVE_PORT": "1"}
FUNCTION_MACRO = object()
C_OPERATORS = re.compile(r"\s*(0[xX][0-9a-fA-F]+[uUlL]*|\d+[uUlL]*|&&|\|\||<<|>>|<=|>=|==|!=|[()+\-*/%<>!~])")
# `&`, `|` and `^` are not read: Python binds them tighter than a comparison, and C binds them looser.


def condition_value(expr, macros):
    """The value of an #if expression (True or False), or None if it names a macro of unknown value or the
    check cannot read it. macros: {name: body, None if known to be undefined, FUNCTION_MACRO}."""
    def known(m):
        name = m.group(1) or m.group(2)
        if name not in macros:
            raise ValueError(name)
        return " 0 " if macros[name] is None else " 1 "
    try:
        expr = re.sub(r"\bdefined\s*(?:\(\s*(\w+)\s*\)|\s+(\w+))", known, expr)
        for _ in range(16):
            names = re.findall(r"\b[A-Za-z_]\w*\b", expr)
            if not names:
                break
            for name in names:
                body = macros.get(name, FUNCTION_MACRO)
                if body is FUNCTION_MACRO or (body is not None and not body.strip()):
                    return None
                expr = re.sub(rf"\b{name}\b", " 0 " if body is None else f" ({body}) ", expr)
        else:
            return None
    except ValueError:
        return None
    pos, out = 0, []
    expr = expr.rstrip()
    while pos < len(expr):
        m = C_OPERATORS.match(expr, pos)
        if not m:
            return None
        out.append(m.group(1))
        pos = m.end()
    while "!" in out:  # fold `!NUMBER`; `not` binds less tightly in Python than `!` in C
        k = len(out) - 1 - out[::-1].index("!")
        if k + 1 >= len(out) or not out[k + 1][0].isdigit():
            return None
        try:
            out[k:k + 2] = ["0" if int(re.sub(r"[uUlL]+$", "", out[k + 1]), 0) else "1"]
        except ValueError:
            return None
    compared = False
    for t in out:  # `a == b == c` is a chain in Python, and `(a == b) == c` in C
        if t in ("<", ">", "<=", ">=", "==", "!="):
            if compared:
                return None
            compared = True
        elif t in ("&&", "||", "(", ")"):
            compared = False
    py = {"&&": " and ", "||": " or ", "/": "//"}
    text = "".join(py.get(t, " " + re.sub(r"[uUlL]+$", "", t) + " ") for t in out)
    try:
        return bool(eval(text, {"__builtins__": {}}, {}))
    except Exception:
        return None


def port_build_code(text, macros=PORT_MACROS):
    """The code of a C file (comments, literals and directives blanked) with every line blanked that the port's
    build does not compile: the branches of #if that its macros make false, and every branch of an #if whose
    value is not known."""
    code = split_source(text)[0]
    lines, macros, stack = code.split("\n"), dict(macros), []  # stack: [active, a branch was taken, known]
    active = lambda: all(f[0] for f in stack)
    for first, last, logical in logical_lines(code):
        m = DIRECTIVE.match(logical)
        if m:
            name, rest = m.group(1), m.group(2).strip()
            outer = all(f[0] for f in stack)
            if name in ("if", "ifdef", "ifndef"):
                word = rest.split()[0] if rest.split() else ""
                expr = rest if name == "if" else (f"defined({word})" if name == "ifdef" else f"!defined({word})")
                value = condition_value(expr, macros) if outer else False
                stack.append([bool(value), bool(value), value is not None or not outer])
            elif name == "elif" and stack:
                f = stack[-1]
                value = condition_value(rest, macros) if outer_of(stack) and f[2] and not f[1] else False
                f[0], f[1], f[2] = bool(value), f[1] or bool(value), f[2] and value is not None
            elif name == "else" and stack:
                f = stack[-1]
                f[0], f[1] = f[2] and outer_of(stack) and not f[1], True
            elif name == "endif" and stack:
                stack.pop()
            elif name in ("define", "undef") and (d := MACRO.match(" " + rest)):
                if outer:
                    macros[d.group(1)] = None if name == "undef" else (FUNCTION_MACRO if d.group(2) else d.group(3))
                elif not all(f[2] for f in stack):  # in a branch of unknown value: the macro's state is unknown
                    macros.pop(d.group(1), None)
        if m or not active():
            for n in range(first - 1, last):
                lines[n] = ""
    return "\n".join(lines)


def outer_of(stack):
    """True if every #if around the innermost one is in a compiled branch."""
    return all(f[0] for f in stack[:-1])


def file_declarations(text, macros=PORT_MACROS):
    """The file-scope declarations that the port's build of a C file compiles, each a tuple of tokens with its
    attributes removed (port_build_code)."""
    return {tuple(t for t, _ in strip_attributes(d)[0]) for d in statements(c_tokens(port_build_code(text, macros)))}


def linked_scripts(port=PORT):
    """The linker scripts that the build links: each `.ld` path that a `target_link_options` call of
    port/CMakeLists.txt passes, bare or after `-T`. Comments, LINK_DEPENDS and
    other calls do not count."""
    text = re.sub(r"#[^\n]*", " ", (Path(port) / "CMakeLists.txt").read_text(errors="replace"))
    scripts = []
    for m in re.finditer(r"\btarget_link_options\s*\(([^()]*)\)", text):
        for arg in m.group(1).split():
            arg = re.sub(r"^-Wl,-T,|^-T", "", arg).replace("${CMAKE_CURRENT_SOURCE_DIR}", str(port))
            if arg.endswith(".ld") and "$" not in arg and Path(arg).is_file():
                scripts.append(Path(arg))
    return scripts


# The head of an output section that places a layout header's variables: a name .port_NAME, no address, and no
# type but NOLOAD (INFO, COPY, DSECT and OVERLAY give no memory).
PLACING_HEAD = re.compile(r"\s*\.port_[a-z0-9_]+\s*(\(\s*NOLOAD\s*\))?\s*:\s*")
INPUT_PATTERN = re.compile(r"KEEP\s*\(\s*\*\s*\(([^()]*)\)\s*\)|\*\s*\(([^()]*)\)")


def output_sections(text):
    """(head, body) of each output section statement of each SECTIONS block of a linker script whose comments
    are removed. head is the text from the end of the statement before up to the `{`."""
    found = []
    for block in re.finditer(r"\bSECTIONS\s*\{", text):
        depth, start, head = 1, block.end(), block.end()
        for i in range(block.end(), len(text)):
            if text[i] == "{":
                depth += 1
                if depth == 2:
                    start = i
            elif text[i] == "}":
                depth -= 1
                if depth == 1:
                    found.append((text[head:start], text[start + 1:i]))
                    head = i + 1
                elif depth == 0:
                    break
            elif text[i] == ";" and depth == 1:
                head = i + 1
    return found


def linker_sections(scripts):
    """The section names that the linker scripts place for a layout header.
    A NAME counts if `*(NAME)` or `KEEP(*(NAME))` is in an output section of SECTIONS whose head matches
    PLACING_HEAD and whose body holds only such input patterns, and if no input pattern of any other output
    section of the scripts can match NAME. ld puts an input section in the first output section whose pattern
    matches it, so a pattern in /DISCARD/, .init_array or .text, before or after, takes the name away. The
    generated stubs.ld only assigns symbols (port/tools/genstubs.py), so it places nothing."""
    sections = []
    for path in scripts:
        sections += output_sections(re.sub(r"/\*.*?\*/", " ", Path(path).read_text(errors="replace"), flags=re.S))
    candidates = {}
    for index, (head, body) in enumerate(sections):
        if PLACING_HEAD.fullmatch(head) and not INPUT_PATTERN.sub(" ", body).strip():
            for m in INPUT_PATTERN.finditer(body):
                for name in (m.group(1) or m.group(2) or "").split():
                    candidates.setdefault(name, set()).add(index)
    placed = set()
    for name, where in candidates.items():
        if len(where) == 1 and not any(fnmatch.fnmatchcase(name, token) for index, (_, body) in enumerate(sections)
                                       if index not in where for token in section_patterns(body)):
            placed.add(name)
    return placed


def section_patterns(body):
    """The words of an output section's body that can be input section patterns: each word inside parentheses
    at any depth that no "(" follows. A word that "(" follows is a file pattern or a keyword (`*`, `foo.o`,
    `KEEP`, `SORT`, `EXCLUDE_FILE`). So `*(EXCLUDE_FILE(*crt0.o) port_x)` gives `*crt0.o` and `port_x`.
    A file pattern in the result can only fail closed."""
    tokens, depth, words = re.findall(r"[()]|[^\s()]+", body), 0, []
    for k, token in enumerate(tokens):
        depth += {"(": 1, ")": -1}.get(token, 0)
        if token not in "()" and depth > 0 and (k + 1 == len(tokens) or tokens[k + 1] != "("):
            words.append(token)
    return words


SECTION_NAME = re.compile(r"port_[a-z0-9_]+")


def section_failures(rel, text, count, placed):
    """Failures of the section names of a layout header. count: the number of `section` attributes that
    strip_attributes found. The names are read from the raw text, since split_source blanks literals."""
    code, failures, names = split_source(text)[0], [], []
    starts = [0] + [m.end() for m in re.finditer("\n", code)]
    for first, last, logical in logical_lines(code):  # blank the directives, keep the offsets
        if DIRECTIVE.match(logical):
            a, b = starts[first - 1], starts[last] - 1 if last < len(starts) else len(code)
            code = code[:a] + re.sub(r"[^\n]", " ", code[a:b]) + code[b:]
    for m in re.finditer(r"\b_*section_*\s*\(\s*\"([^\"\n]*)\"\s*\)", code):
        names.append((text[m.start(1):m.end(1)], code.count("\n", 0, m.start()) + 1))
    if len(names) != count:
        failures.append(f"{rel}: a section attribute whose name is not one string literal. Write "
                        "section(\"port_NAME\").")
    for name, line in names:
        if not SECTION_NAME.fullmatch(name):
            failures.append(f"{rel}:{line}: the section \"{name}\" in a layout header. A section name matches "
                            f"port_[a-z0-9_]+, so a variable cannot go into .text, .rodata, .init_array or another "
                            f"section of the compiler or the linker. {LAYOUT_RULE}")
        elif name not in placed:
            failures.append(f"{rel}:{line}: the section \"{name}\" is not placed by a linker script of the build "
                            f"(`*({name})` in an output section .port_NAME of a script that port/CMakeLists.txt links). "
                            f"A layout header places a variable only where a port linker script puts it.")
    return failures


def is_function(tokens):
    """True if a declaration's declarator ends in a parameter list that follows its name."""
    if not tokens or tokens[-1] != ")":
        return False
    depth = 0
    for k in range(len(tokens) - 1, -1, -1):
        depth += {")": 1, "(": -1}.get(tokens[k], 0)
        if depth == 0:
            return k > 0 and re.match(r"[A-Za-z_]", tokens[k - 1]) is not None and tokens[k - 1] not in (
                "__attribute__", "__attribute")
    return False


def without_initializer(words):
    """The declaration `words` (tokens without attributes) with its initializer left out, or None. Only a
    declaration of one declarator with an initializer at file scope has this form: the tokens before its `=`. A
    comma outside brackets, before or after the `=`, means more than one declarator, so the result is None. A
    layout header may repeat a file's definition in this form."""
    depth, equals = 0, None
    for k, t in enumerate(words):
        if t in ("(", "[", "{"):
            depth += 1
        elif t in (")", "]", "}"):
            depth -= 1
        elif depth == 0 and t == ",":
            return None  # more than one declarator: `a, b = 2` or `a = 1, b`
        elif depth == 0 and t == "=" and equals is None:
            equals = k
    return words[:equals] if equals else None


def check_layout_header(rel, text, game_files, include_dirs=(), placed=frozenset()):
    """Failures of one layout header against the rule. game_files: {game file: its text}, the files that
    gamebuild.tsv forces it into. include_dirs: the game's include path, for its #include lines. placed: the
    section names that the port's linker scripts place (linker_sections)."""
    failures, sections = [], 0
    code, directives = blank_directives(split_source(text)[0])
    for line, name, rest in directives:
        if name == "define":
            failures.append(f"{rel}:{line}: a macro (#define) in a layout header. {LAYOUT_RULE}")
        elif name == "pragma":
            failures.append(f"{rel}:{line}: a pragma in a layout header. {LAYOUT_RULE}")
        elif name != "include":
            failures.append(f"{rel}:{line}: #{name} in a layout header. It holds no directive but #include. "
                            + LAYOUT_RULE)
        else:
            target = rest.strip()[1:-1] if rest.strip()[:1] in "<\"" else None
            if not plain_path(target) or not any((Path(d) / target).is_file() for d in include_dirs):
                failures.append(f"{rel}:{line}: #include {rest.strip()} in a layout header. It includes only game or "
                                "SDK headers that its declarations need.")
    tokens = c_tokens(code)
    for t, line in tokens:
        if t in LAYOUT_DENY:
            failures.append(f"{rel}:{line}: {LAYOUT_DENY[t]} in a layout header. {LAYOUT_RULE}")
    for k, (t, line) in enumerate(tokens):
        if t == "{":
            what = "a function body" if k and tokens[k - 1][0] == ")" else "a type or initializer body"
            failures.append(f"{rel}:{line}: {what} (`{{`) in a layout header. It defines nothing. {LAYOUT_RULE}")
            return failures
        if t == "[" and k + 1 < len(tokens) and tokens[k + 1][0] == "[":
            failures.append(f"{rel}:{line}: a `[[...]]` attribute in a layout header. Use __attribute__((...)).")
    if tokens and tokens[-1][0] != ";":
        failures.append(f"{rel}:{tokens[-1][1]}: code after the last `;` of a layout header. It would join the "
                        f"game file's first declaration. {LAYOUT_RULE}")
    known = {}
    for f, game_text in game_files.items():
        decls = file_declarations(game_text)
        known[f] = decls | {d for d in map(without_initializer, decls) if d}
    for decl in statements(tokens):
        line = decl[0][1]
        if any(t == "=" for t, _ in decl):
            failures.append(f"{rel}:{line}: an initializer (`=`) in a layout header. {LAYOUT_RULE}")
            continue
        bare, names = strip_attributes(decl)
        words = tuple(t for t, _ in bare)
        sections += sum(name == "section" for name, _ in names)
        for name, at in names:
            if name not in LAYOUT_ATTRIBUTES:
                failures.append(f"{rel}:{at}: the attribute `{name}` in a layout header. Only "
                                f"{', '.join(LAYOUT_ATTRIBUTES)} keep or place a variable. {LAYOUT_RULE}")
        if any(t in ("__attribute__", "__attribute") for t in words):
            failures.append(f"{rel}:{line}: an attribute that the check cannot read. Write __attribute__((...)).")
        elif is_function(words):
            failures.append(f"{rel}:{line}: a function declaration in a layout header. {LAYOUT_RULE}")
        elif any(t in LAYOUT_DENY for t in words):
            continue
        else:
            for f, decls in sorted(known.items()):
                if words not in decls:
                    failures.append(f"{rel}:{line}: `{' '.join(words)}` is not a file-scope declaration of {f}. With "
                                    "its attributes removed, a declaration repeats the file's own, token for token "
                                    "(it may leave out the initializer of a definition of one variable): "
                                    "no change of type, no variable that the file does not declare, and none that the "
                                    f"port's build of the file does not compile (VERSION_US). {LAYOUT_RULE}")
    return failures + section_failures(rel, text, sections, placed)


def check_layout_headers(gamebuild, overlay, include_dirs, conker=CONKER, port=PORT):
    """(number of layout headers, failures): the forced headers of gamebuild.tsv that resolve under the
    overlay directory, each checked against the rule (check_layout_header). port: the directory of the
    CMakeLists.txt that names the linker scripts (linked_scripts)."""
    if not Path(gamebuild).exists():
        return 0, []
    failures, layout = [], {}
    for game, flag, header in forced_headers(Path(gamebuild).read_text()):
        if not plain_path(header):
            failures.append(f"{Path(gamebuild).name}: {game}: -{flag} {header}. A forced header is named by a "
                            "relative path with no `..`.")
        elif flag == "imacros":
            failures.append(f"{Path(gamebuild).name}: {game}: -imacros {header}. A forced header of macros is not "
                            f"allowed. {LAYOUT_RULE}")
        elif (Path(overlay) / header).is_file():
            layout.setdefault(header, []).append(game)
        elif not any((Path(d) / header).is_file() for d in include_dirs):
            failures.append(f"{Path(gamebuild).name}: {game}: -include {header} is neither a port header under "
                            "port/include nor a game or SDK header.")
    for header, games in sorted(layout.items()):
        rel = f"port/include/{header}"
        if "*" in games:
            failures.append(f"{Path(gamebuild).name}: a `*` row forces {rel} into every game file. A layout header "
                            "is forced into named game files only.")
        texts = {g: (Path(conker) / g).read_text(errors="replace") for g in games
                 if g != "*" and (Path(conker) / g).is_file()}
        failures += check_layout_header(rel, (Path(overlay) / header).read_text(errors="replace"), texts,
                                        include_dirs, linker_sections(linked_scripts(port)))
    return len(layout), failures


# The allowed options of port/gamebuild.tsv: (game file or *, options, reason). A game file of None is any named
# game file (not *), and an option that ends in `/` is a header path that starts with it.
GAMEBUILD_ALLOWED = (
    ("*", ("-DGLOBAL_ASM(...)=",), "the IDO build's GLOBAL_ASM blocks of MIPS padding are empty on the host"),
    ("src/init/Audio/Tune/tune.c", ("-include", "conker/music.h"),
     "a dialect setting from before the rule: C needs struct MusicTrack complete before tuneArray"),
    ("src/game/Sprite/LevelSprites/levelsprites.c", ("-include", "conker/sprite.h"),
     "a dialect setting from before the rule: C needs SpriteTexSize and LevelSprite complete before the arrays"),
    (None, ("-include", "port/"),
     "a layout header, with its own rule and limit (port/CONTRIBUTING.md, \"Layout headers\")"),
)


def option_groups(flags):
    """The options of a row: `-include HEADER` is one option of two words, every other word is one option."""
    out, i = [], 0
    while i < len(flags):
        n = 2 if flags[i] == "-include" and i + 1 < len(flags) else 1
        out.append(tuple(flags[i:i + n]))
        i += n
    return out


def allowed_option(game, option, allowed):
    """The reason of the allowed form of one option of a row, or None."""
    for file, form, reason in allowed:
        if file != game and not (file is None and game != "*"):
            continue
        if option == form or (len(option) == len(form) and form[-1].endswith("/") and option[:-1] == form[:-1]
                                and option[-1].startswith(form[-1])):
            return reason
    return None


def check_gamebuild(gamebuild, allowed=GAMEBUILD_ALLOWED):
    """(report, failures): each row's options of gamebuild.tsv against the allowed list. The rows are read as
    port/tools/gamebuild.py reads them (shlex)."""
    report, failures = [], []
    if not Path(gamebuild).exists():
        return report, failures
    name = Path(gamebuild).name
    for line in Path(gamebuild).read_text().splitlines():
        parts = line.split("\t")
        if not line.strip() or line.startswith("#"):
            continue
        if len(parts) != 3:
            failures.append(f"{name}: {line[:60]}: want FILE<TAB>FLAGS<TAB>REASON.")
            continue
        try:
            flags = shlex.split(parts[1])
        except ValueError as e:
            failures.append(f"{name}: {parts[0]}: options that shlex cannot read ({e}).")
            continue
        for option in option_groups(flags):
            reason = allowed_option(parts[0], option, allowed)
            if reason is None:
                failures.append(f"{name}: {parts[0]}: the option `{' '.join(option)}` is not in the allowed list of "
                                "port/tools/porteditcheck.py (GAMEBUILD_ALLOWED). A row of gamebuild.tsv may not "
                                "define or undefine a macro for a game file, or force a header by another spelling. "
                                "A new form needs a maintainer's review.")
            else:
                report.append(f"{name}: {parts[0]}: `{' '.join(option)}`: allowed, {reason}")
    return report, failures


def base_layout_count(repo, commit, gamebuild, overlay):
    """The number of layout headers at commit: forced headers of gamebuild.tsv there that exist under the
    overlay directory there. None if the base has no gamebuild.tsv."""
    top = Path(git(repo, "rev-parse", "--show-toplevel").strip()).resolve()
    rel = lambda p: Path(p).resolve().relative_to(top).as_posix()
    shown = subprocess.run(["git", "-C", str(repo), "show", f"{commit}:{rel(gamebuild)}"], capture_output=True,
                           text=True)
    if shown.returncode != 0:
        return None
    headers = {h for _, flag, h in forced_headers(shown.stdout) if flag == "include"}
    return sum(subprocess.run(["git", "-C", str(repo), "cat-file", "-e", f"{commit}:{rel(overlay)}/{h}"],
                              capture_output=True).returncode == 0 for h in headers)


def source_of(repo, source_base):
    """(branch or None, commit or ORIGINAL, the names that its conditionals test) of the source base."""
    if source_base is None and portbase.is_private(repo):
        source_base = SOURCE_BASE
    if source_base is None:
        return None, ORIGINAL, original_condition_names(repo)
    commit = portbase.find(repo, source_base).commit
    if git(repo, "grep", "--no-color", "-l", "-w", "NATIVE_PORT", commit, "--", *GAME_SOURCE, codes=(0, 1)).strip():
        raise ratchet.BaseError(f"the game source of {source_base} ({commit[:10]}) has port edits, so it cannot be a "
                                "source base. Name a commit without them, or leave --source-base out.")
    return source_base, commit, base_condition_names(repo, commit)


def run(repo, limits, base_ref, source_base, overlay=None, layout=None):
    """(rows, notes, failures) of the whole check. source_base: a branch, or None (see source_of).
    overlay: (overlay directory, manifest, include directories), or None to leave the overlay out. layout: (gamebuild.tsv, overlay directory, include
    directories, conker directory), or None to leave the layout headers out."""
    try:
        source_base, commit, names = source_of(repo, source_base)
        sites, failures = scan(repo, names, commit)
        limit_base = portbase.find(repo, base_ref)
        more, source_notes = check_site_readers(repo, limit_base)
        if commit is ORIGINAL:
            original = check_original(repo, limit_base)
            more, source_notes = more + original[0], source_notes + original[1]
        else:
            more += check_changes(repo, sites, source_base)[0]
        base_text, note, base_commit = ratchet.base_text(limits, base_ref)
        base = None if base_text is None else ratchet.parse_limits(base_text, f"{Path(limits).name} of the base")
        previous = base_sites(repo, base_commit)
        failures += check_site_kinds(previous, sites)
        base_counts = site_counts(previous) if base is not None else {}
        if base is not None and "phase6_edits" not in base:
            base["phase6_edits"] = (base_counts["phase6_edits"], 0)
        if base is not None and overlay is not None:
            replaced = base_overlay_count(repo, base_commit, overlay[1])
            if replaced is not None:
                base_counts["overlay_replaces"] = replaced
        if base is not None and layout is not None:
            forced = base_layout_count(repo, base_commit, layout[0], layout[1])
            base_counts["layout_headers"] = forced or 0
            if "layout_headers" not in base:  # the change that adds the row: the base's own count, no pending
                base["layout_headers"] = (base_counts["layout_headers"], 0)
        other_paths = ratchet.other_changes(repo, base_commit)
    except ratchet.BaseError as e:
        return [], [], [f"no base: {e} The check needs the base of the limits (--base-ref)"
                        + (f" and the source base ({source_base})." if source_base else ".")]
    own = ratchet.read_limits(limits)
    counts = site_counts(sites)
    if "phase6_edits" not in own and not counts["phase6_edits"]:
        if base is not None and (base_counts["phase6_edits"] or base["phase6_edits"] != (0, 0)):
            failures.append(f"phase6_edits: cannot remove this row. Its base count ({base_counts['phase6_edits']}) "
                            f"and limit ({base['phase6_edits'][0]}) must both be zero with no pending edits.")
        del counts["phase6_edits"]
    failures += more
    if overlay is not None:
        counts["overlay_replaces"], more = check_overlay(*overlay)
        failures += more
    report = []
    if layout is not None:
        counts["layout_headers"], more = check_layout_headers(*layout)
        failures += more
        report, more = check_gamebuild(layout[0])
        failures += more
    rfail, notes, rows = ratchet.compare(counts, own, base, limit_name=Path(limits).name,
                                         other_paths=other_paths, base_counts=base_counts)
    return rows, [note] + source_notes + notes + report + uses_report(repo, sites), failures + rfail


def main():
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("--repo", type=Path, default=REPO, help=argparse.SUPPRESS)
    ap.add_argument("--limits", type=Path, default=PORT / "portedits_max.txt")
    ap.add_argument("--base-ref")
    ap.add_argument("--source-base")
    ap.add_argument("--manifest", type=Path, default=MANIFEST)
    ap.add_argument("--list", action="store_true")
    args = ap.parse_args()
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="backslashreplace")  # a file name that is not UTF-8
    if args.list:
        try:
            _, commit, names = source_of(args.repo, args.source_base)
        except ratchet.BaseError:
            commit, names = None, None
        sites = scan(args.repo, names, commit)[0]
        for site in sites:
            print(f"{site.rel}:{site.start}-{site.end}: {site.kind} {site.opening}"
                  + "".join(f" (redefines {n})" for n, _ in site.redefined))
        print("\n".join(uses_report(args.repo, sites)))
        return
    dirs = game_include_dirs()
    overlay = (OVERLAY, args.manifest, dirs)
    layout = (GAMEBUILD, OVERLAY, dirs, CONKER)
    rows, notes, failures = run(args.repo, args.limits, args.base_ref, args.source_base, overlay, layout)
    for note in notes:
        print(note)
    for key, n, limit in rows:
        print(f"{key:18} {n:5}  (limit {'none' if limit is None else limit})")
    if failures:
        sys.exit("FAIL:\n  " + "\n  ".join(failures))
    if source := args.source_base or (SOURCE_BASE if portbase.is_private(args.repo) else None):
        print(f"game source: no change outside counted port edits (against the merge base with {source})")
    else:
        print("game source: no change for the port outside counted port edits")
    print(f"header overlay: every file of port/include is in {args.manifest.name}")
    print(f"layout headers: each forced port header of {GAMEBUILD.name} only re-declares its game file's variables")
    print(f"{GAMEBUILD.name}: every option is in the allowed list")


if __name__ == "__main__":
    main()
