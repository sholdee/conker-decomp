#!/usr/bin/env python3
"""Give the game's float-to-unsigned conversions IDO's result (port/docs/questions.md, question 78), and in the 64-bit
build zero-extend the game's integer-to-pointer conversions (port/docs/questions.md, question 2).

    idorewrite.py [--zext-pointers [--defs=FILE] | --high-pointers=H --defs=FILE] COMPILER ARG...
                                                      (CMake's C_COMPILER_LAUNCHER of the game target, Clang builds)

C leaves the conversion of a float or a double to an unsigned integer undefined when the value is out of the
destination's range. IDO, the compiler of the original, converts with its own sequence: a value of -1 or less
gives all ones. Clang on x86 gives the low bits of a signed conversion. So the port and the N64 differ for every
value of -2 or less (port/src/platform/idoconv.c has the sequence and the measurements).

For each game object this launcher runs three steps in place of the one compile:

1. The compile command with `-S -emit-llvm -Xclang -disable-llvm-passes` in place of `-c`: the front end only. The
   IR keeps every attribute of the build's optimization level, and no optimization has run. The front end still
   folds a conversion of a constant in a static initializer (`u8 g = (u8)-3.0f;` gives 0, not IDO's 0xff). No
   game file has such a constant out of range, but the rewrite cannot see one.
2. rewrite(): each conversion `fptoui` (Clang writes it as llvm.experimental.constrained.fptoui under
   -ffp-exception-behavior=maytrap, ADR 0010) from float or double to i8, i16 or i32 becomes a call of
   port_idoF2U or port_idoD2U, and a trunc for i8 and i16. It fails on any form of fptoui that it does not know,
   and on any fptoui left after the rewrite, so a compiler update that changes the form stops the build.
3. The compile command again on the rewritten IR (`-x ir`), with the build's flags: the optimizer, the address
   sanitizer of Debug and the code generator run as in a direct compile.

The number of rewritten conversions goes to OUT.ido (one line), and port/tools/idoconvcheck.py compares the
total with port/idoconv.txt. A command that is not a compile of one C file to one object runs unchanged.

--zext-pointers (the 64-bit build, PORT_64BIT only; port/CMakeLists.txt) adds a second rewrite to step 2,
zext_pointers(). The game keeps addresses in 32-bit integers, and its memory lies in the low 4 GB, so the host
pointer of an address word is the word, zero-extended. At -m64 the front end widens the integer of a cast to a
pointer to 64 bits first: a signed one (s32, s16, s8) by sign extension, so a KSEG0 address 0x8xxxxxxx becomes the
pointer 0xFFFFFFFF8xxxxxxx. The rewrite keeps the address arithmetic at 32 bits, as on the N64: each operand of an
`inttoptr i64` that is not already a zero extension of 32 bits or fewer is truncated to 32 bits and zero-extended
again. A rule that rewrote only an operand that is a sign extension would miss the sums of rain.c and allocator.c,
where a `sizeof` (a 64-bit size_t) makes the sum 64-bit, so that the sign extension sits inside it.
The truncation gives the N64's 32-bit result only when the low
32 bits of each step depend only on the low 32 bits of its operands. So the operand must be a chain of add, sub,
mul, and, or, xor and shl by a constant, over leaves that are a sign or zero extension of 32 bits or fewer, or a
constant. The rewrite stops by name on anything else in the chain: a division, a right shift, a ptrtoint, a load,
an argument, a phi or any other instruction (chain_error()). A folded constant from -2^31 to -1, such as the
`(void *)-1` of dynamicsound.c, becomes 2^32 plus the value, in instructions and in constant expressions of code
and of global initializers. The rewrite fails on any form of inttoptr that it does not know, and checks the result
again. The number of rewritten operands and constants goes to OUT.zext (one line), and idoconvcheck.py compares
the total of a 64-bit tree with the key pointer_zexts of port/idoconv.txt. Without the option the IR is unchanged
by this rewrite, so the 32-bit builds do not change. Pointers that reach game code with no cast (a union, a
memcpy, an unprototyped call) are not conversions, and the rewrite does not see them.

--zext-pointers --defs=FILE (each 64-bit Clang build of the game without PORT_WINDOW_H) adds rule R2
of the high mode below with H = 0, at direct calls only (zext_calls()): where the definition takes a pointer, an i32
argument goes as an i64 with its top half 0, and so does an i32 size of memcpy (a size_t). FILE is the table of the
game's definitions (port/tools/gamedefs.py). The count goes to OUT.argzext (one line), and idoconvcheck.py compares the
total of a 64-bit tree with the key call_arg_zexts of port/idoconv.txt.

--high-pointers=H --defs=FILE (the macOS layout, PORT_WINDOW_H only; ADR 0021, "macOS layout") is the high mode, in
place of --zext-pointers. Each fixed range of the game sits at H + its 32-bit address, so the rewrite applies rules R1
to R5 and R8 (high_rewrite(), and the comment above HIGH_KEYS): every integer-to-pointer
conversion gives H + its low 32 bits, i32 arguments that reach a pointer parameter or a variadic tail go as i64 with H
on top, and the pointer result of an indirect call keeps its 64 bits only inside the program image. FILE is the table of the game's
definitions (port/tools/gamedefs.py). The counts of each rule go to OUT.high (one line `KEY N` each), and
idoconvcheck.py compares the Linux sums with the keys window_* of port/idoconv.txt. On Apple arm64 only,
R9 also narrows fixed arguments at four direct callees. applecheck.py checks that count.
"""
import json
import os
import re
import subprocess
import sys

KNOWN_TYPES = {"i8", "i16", "i32"}
HELPER = {"float": "port_idoF2U", "double": "port_idoD2U"}

# %x = [tail ]call iN @llvm.experimental.constrained.fptoui.iN.f32(float V, metadata !"fpexcept.E") [#A][, !dbg ...]
CONSTRAINED = re.compile(
    r'^(?P<indent>\s*)(?P<dst>%[-\w.$]+) = (?:tail |notail )?call (?P<int>i\d+) '
    r'@llvm\.experimental\.constrained\.fptoui\.(?P<int2>i\d+)\.(?P<fty>f32|f64)\('
    r'(?P<src>float|double) (?P<val>[^,()]+), metadata !"fpexcept\.(?:strict|maytrap|ignore)"\)(?P<tail>.*)$')
# %x = fptoui float V to iN[, !dbg ...]
PLAIN = re.compile(
    r'^(?P<indent>\s*)(?P<dst>%[-\w.$]+) = fptoui (?P<src>float|double) (?P<val>[^ ,()]+) to (?P<int>i\d+)'
    r'(?P<tail>(?:, !.*)?)$')
DECLARE = re.compile(r'^declare .*@llvm\.experimental\.constrained\.fptoui\.')


class RewriteError(Exception):
    pass


def rewrite(text):
    """The IR with each known fptoui replaced, and the number replaced. Raises RewriteError on any other form."""
    out = []
    count = 0
    for number, line in enumerate(text.split("\n"), 1):
        if "fptoui" not in line or DECLARE.match(line):
            out.append(line)
            continue
        m = CONSTRAINED.match(line)
        if m:
            if m["int"] != m["int2"] or {"f32": "float", "f64": "double"}[m["fty"]] != m["src"]:
                raise RewriteError("line %d: the types of the intrinsic do not match: %s" % (number, line.strip()))
            # the call keeps the intrinsic's call-site attributes (strictfp) and its debug location
            tail = m["tail"]
        else:
            m = PLAIN.match(line)
            if not m:
                raise RewriteError("line %d: a form of fptoui that the rewrite does not know: %s"
                                   % (number, line.strip()))
            tail = m["tail"]
        if m["int"] not in KNOWN_TYPES:
            raise RewriteError("line %d: fptoui to %s (only i8, i16 and i32 are known): %s"
                               % (number, m["int"], line.strip()))
        call = "call i32 @%s(%s %s)%s" % (HELPER[m["src"]], m["src"], m["val"].strip(), tail)
        if m["int"] == "i32":
            out.append("%s%s = %s" % (m["indent"], m["dst"], call))
        else:
            temp = "%%ido.f2u.%d" % count
            out.append("%s%s = %s" % (m["indent"], temp, call))
            dbg = re.search(r", !dbg ![0-9]+", tail)
            out.append("%s%s = trunc i32 %s to %s%s" % (m["indent"], m["dst"], temp, m["int"],
                                                          dbg.group(0) if dbg else ""))
        count += 1
    result = "\n".join(out)
    for number, line in enumerate(result.split("\n"), 1):
        if "fptoui" in line and not DECLARE.match(line):
            raise RewriteError("line %d: fptoui left after the rewrite: %s" % (number, line.strip()))
    if count:
        for name, ty in (("port_idoF2U", "float"), ("port_idoD2U", "double")):
            if "@%s(" % name in result and not re.search(r"^declare i32 @%s\(" % name, result, re.M):
                result += "\ndeclare i32 @%s(%s)\n" % (name, ty)
    return result, count


# The 64-bit build (--zext-pointers). The forms of Clang 18 with opaque pointers:
#   %x = inttoptr i64 %v to ptr[, !dbg ...]       an instruction
#   inttoptr (i64 C to ptr)                         a constant expression, in code or in a global initializer
INTTOPTR_INST = re.compile(
    r'^(?P<indent>\s*)(?P<dst>%[-\w.$]+) = inttoptr (?P<ty>i\d+) (?P<val>%[-\w.$]+|-?\d+) to ptr(?P<tail>(?:, !.*)?)$')
INTTOPTR_CONST = re.compile(r'inttoptr \((?P<ty>i\d+) (?P<val>-?\d+) to ptr\)')
INTTOPTR_ANY = re.compile(r'\binttoptr\b')
DEF = re.compile(r'^\s*(%[-\w.$]+) = (.*)$')
ZEXT32 = re.compile(r'zext (?:nneg )?i(\d+) ')


def int_width(ty):
    return int(ty[1:])


def zext_constant(ty, value, number, line):
    """The constant of an inttoptr from ty, zero-extended from 32 bits, and whether it changed."""
    v = int(value)
    if int_width(ty) < 64:
        # LLVM zero-extends an inttoptr from a narrower integer: the N64's value already
        if int_width(ty) > 32:
            raise RewriteError("line %d: inttoptr from %s: %s" % (number, ty, line.strip()))
        return value, False
    if int_width(ty) > 64:
        raise RewriteError("line %d: inttoptr from %s: %s" % (number, ty, line.strip()))
    if -(1 << 31) <= v < 0:
        return str(v + (1 << 32)), True
    if 0 <= v < (1 << 32):
        return value, False
    raise RewriteError("line %d: a pointer constant out of the 32-bit range: %s" % (number, line.strip()))


CHAIN_OP = re.compile(r'^(?P<op>add|sub|mul|and|or|xor|shl)(?: nuw| nsw| disjoint| exact)* i64 (?P<a>[^,]+), (?P<b>.+?)'
                      r'(?:, !.*)?$')
CHAIN_LEAF = re.compile(r'^(?:sext|zext)(?: nneg)? i(?P<w>\d+) [^ ]+ to i64(?:, !.*)?$')
CONSTANT = re.compile(r'^-?\d+$')


def chain_error(val, defs):
    """None if the i64 value val is a chain whose low 32 bits are the N64's (CHAIN_OP over CHAIN_LEAF leaves and
    constants), else the first name or instruction that is not."""
    todo, seen = [val], set()
    while todo:
        v = todo.pop().strip()
        if CONSTANT.match(v) or v in seen:
            continue
        seen.add(v)
        rhs = defs.get(v)
        if rhs is None:
            return "%s, which is not an instruction of the function (an argument or a global)" % v
        m = CHAIN_OP.match(rhs)
        if m:
            if m["op"] == "shl" and not CONSTANT.match(m["b"].strip()):
                return "%s = %s (a shift by a variable)" % (v, rhs)
            todo += [m["a"], m["b"]]
            continue
        leaf = CHAIN_LEAF.match(rhs)
        if leaf and int(leaf["w"]) <= 32:
            continue
        return "%s = %s" % (v, rhs)
    return None


def function_defs(lines):
    """For each line, the definitions (name: right-hand side) of the whole function that holds it. A value can be
    defined after its use in the text, in a later block."""
    result = []
    defs = {}
    for line in lines:
        if line.startswith("define "):
            defs = {}
        m = DEF.match(line)
        if m:
            defs[m.group(1)] = m.group(2)
        result.append(defs)
    return result


def zext_pointers(text):
    """The IR with each operand of an inttoptr zero-extended from 32 bits, and the number of operands and constants
    rewritten. Raises RewriteError on any other form of inttoptr."""
    lines = text.split("\n")
    out = []
    count = 0
    all_defs = function_defs(lines)
    for number, line in enumerate(lines, 1):
        defs = all_defs[number - 1]
        if "inttoptr" not in line:
            out.append(line)
            continue
        total = len(INTTOPTR_ANY.findall(line))
        m = INTTOPTR_INST.match(line)
        if m and m["val"].startswith("%"):
            ty, val = m["ty"], m["val"]
            if int_width(ty) < 64:
                if int_width(ty) > 32:
                    raise RewriteError("line %d: inttoptr from %s: %s" % (number, ty, line.strip()))
                out.append(line)
                continue
            if int_width(ty) > 64:
                raise RewriteError("line %d: inttoptr from %s: %s" % (number, ty, line.strip()))
            z = ZEXT32.match(defs.get(val, ""))
            if z and int(z.group(1)) <= 32:
                out.append(line)
                continue
            why = chain_error(val, defs)
            if why:
                raise RewriteError("line %d: the operand of an inttoptr is not a chain of add, sub, mul, and, or, xor "
                                   "and shl over 32-bit extensions and constants, so its truncation to 32 bits can "
                                   "differ from the N64's value. It has %s: %s" % (number, why, line.strip()))
            t, e = "%%ptr32.%d.t" % count, "%%ptr32.%d.z" % count
            out.append("%s%s = trunc i64 %s to i32" % (m["indent"], t, val))
            out.append("%s%s = zext i32 %s to i64" % (m["indent"], e, t))
            out.append("%s%s = inttoptr i64 %s to ptr%s" % (m["indent"], m["dst"], e, m["tail"]))
            count += 1
            continue
        found = 0
        if m:  # an instruction with a constant operand
            value, changed = zext_constant(m["ty"], m["val"], number, line)
            line = "%s%s = inttoptr %s %s to ptr%s" % (m["indent"], m["dst"], m["ty"], value, m["tail"])
            count += changed
            found += 1

        def fix(c):
            nonlocal count, found
            found += 1
            value, changed = zext_constant(c["ty"], c["val"], number, line)
            count += changed
            return "inttoptr (%s %s to ptr)" % (c["ty"], value)
        line = INTTOPTR_CONST.sub(fix, line)
        if found != total:
            raise RewriteError("line %d: a form of inttoptr that the rewrite does not know: %s" % (number, line.strip()))
        out.append(line)
    result = "\n".join(out)
    check_zext_pointers(result)
    return result, count


def check_zext_pointers(text):
    """Raises RewriteError if an inttoptr of the rewritten IR can give a pointer that is not a 32-bit value."""
    lines = text.split("\n")
    all_defs = function_defs(lines)
    for number, line in enumerate(lines, 1):
        defs = all_defs[number - 1]
        if "inttoptr" not in line:
            continue
        m = INTTOPTR_INST.match(line)
        if m and m["val"].startswith("%"):
            z = ZEXT32.match(defs.get(m["val"], ""))
            if int_width(m["ty"]) <= 32 or (z and int(z.group(1)) <= 32):
                continue
            raise RewriteError("line %d: inttoptr left after the rewrite: %s" % (number, line.strip()))
        constants = [(m["ty"], m["val"])] if m else []
        constants += [(c["ty"], c["val"]) for c in INTTOPTR_CONST.finditer(line)]
        for ty, value in constants:
            if int_width(ty) == 64 and not 0 <= int(value) < (1 << 32):
                raise RewriteError("line %d: a pointer constant left after the rewrite: %s" % (number, line.strip()))


# The high mode (--high-pointers=H --defs=FILE): rules R1 to R5, R8 and R9 of the macOS layout (ADR 0021, "macOS
# layout"). Each fixed range of the game sits at H + its 32-bit address, with H a
# multiple of 4 GB, so the low 32 bits of a game pointer stay its N64 address.
#   R1  each integer-to-pointer conversion gives H + the low 32 bits of its operand. 0 stays NULL.
#   R2  at each indirect call, and at each direct call where the definition (the table of FILE) takes a pointer, an
#       i32 argument goes as an i64 with H in the top half. 0 stays 0.
#   R3  a pointer result of an indirect call that is inside the program image (port_imageStart to port_imageEnd,
#       host variables) keeps its 64 bits. Any other pointer result gets H + its low 32 bits, and 0 stays NULL.
#   R4  an argument on the stack is widened only where the callee is known to take a pointer: never at an indirect
#       call. Which arguments are on the stack depends on the target (6 integer registers on x86-64, 8 on arm64).
#   R5  a prototyped call whose declaration says i32 where the definition takes a pointer (the 3 calls of
#       particle_spawnSteamParticle in blood.c) is widened by R2. Its count is kept apart.
#   R8  each i32 argument of the variadic tail of a call (direct or indirect, whatever the callee) goes as an i64 with
#       H in the top half, and 0 stays 0 (textqueue.c keeps its text arguments in 32-bit words and
#       forwards one to the formatter for %s). A callee that reads the slot as an int sees the same low 32 bits. The
#       tail starts after the fixed parameters of the call's type, or of the definition when that is variadic and
#       has fewer (x86-64 calls a function with no prototype through a type that lists every argument).
#   R9  Apple arm64 packs fixed stack arguments by width. For these four functions, the caller passes i32 where
#       the definition takes a byte or halfword. Use the definition's width and extension even in registers
#       (docs/research/apple-stack.md).
# Apart from R8, calls of functions that the table does not hold (port and library functions) do not change. Each
# external definition of a game object must be in the table (check_table).
R9_CALLEES = {"particle_spawnJitterParticle", "particle_newStyleParticle", "particle_newSpriteEmitter",
              "particle_spawnImpactMark"}
WINDOW_KEYS = ("r1_conversions", "r2_arguments", "r3_results", "r4_stack_widened", "r4_stack_kept", "r5_arguments",
               "r8_tail_arguments")
HIGH_KEYS = WINDOW_KEYS + ("r9_narrow_arguments",)
# Counted for the report only, not checked: direct calls whose call site expects a pointer where the definition
# returns something else (not rewritten).
INFO_KEYS = ("info_direct_result_not_pointer",)
IMAGE_RANGE = ("port_imageStart", "port_imageEnd")
OPEN, CLOSE = "([{<", ")]}>"


def matching(s, i):
    """The index after the bracket that closes the one at s[i]. Strings in quotes are skipped."""
    depth = 0
    j = i
    while j < len(s):
        ch = s[j]
        if ch == '"':
            j = s.index('"', j + 1)
        elif ch in OPEN:
            depth += 1
        elif ch in CLOSE:
            depth -= 1
            if depth == 0:
                return j + 1
        j += 1
    raise RewriteError("an unbalanced bracket: %s" % s.strip())


def split_top(s, sep=","):
    """s split at each sep outside brackets and quotes."""
    out, start, j = [], 0, 0
    while j < len(s):
        ch = s[j]
        if ch == '"':
            j = s.index('"', j + 1)
        elif ch in OPEN:
            j = matching(s, j) - 1
        elif ch == sep:
            out.append(s[start:j])
            start = j + 1
        j += 1
    out.append(s[start:])
    return [x for x in (p.strip() for p in out) if x]


def tokens(s):
    """The words of s outside brackets: a bracketed group, with the word that it follows, is one token."""
    return split_top(s, " ")


GLOBAL_NAME = re.compile(r'@(?:[-\w.$]+|"[^"]*")')
VALUE_NAME = re.compile(r'[%@](?:[-\w.$]+|"[^"]*")')


def find_callee(s):
    """(start, end) of the first name in s, outside brackets, that an argument list follows, or None."""
    j = 0
    while j < len(s):
        ch = s[j]
        if ch in OPEN:
            j = matching(s, j)
            continue
        if ch in "%@" and (j == 0 or s[j - 1] == " "):
            m = VALUE_NAME.match(s, j)
            if m and s.startswith("(", m.end()):
                return j, m.end()
            if m:
                j = m.end()
                continue
        j += 1
    return None


def unquote(name):
    return name[2:-1] if name.startswith('@"') else name[1:]


ARG_FLAGS = {"noundef", "signext", "zeroext", "inreg", "nonnull", "noalias", "nocapture", "readonly", "writeonly",
             "readnone", "returned", "nest", "immarg", "noundef", "nofree"}
ARG_TYPED = re.compile(r'^(byval|sret|byref|inalloca|preallocated|elementtype|dereferenceable|dereferenceable_or_null|'
                       r'align|alignstack)\(')


def parse_arg(text):
    """(type, attributes, value) of one argument or parameter of IR."""
    words = tokens(text)
    if not words:
        raise RewriteError("an empty argument")
    ty, rest = words[0], words[1:]
    attrs = []
    while rest and (rest[0] in ARG_FLAGS or ARG_TYPED.match(rest[0]) or rest[0] == "align"):
        if rest[0] == "align" and len(rest) > 1:
            attrs.append("align " + rest[1])
            rest = rest[2:]
            continue
        attrs.append(rest[0])
        rest = rest[1:]
    return ty, attrs, " ".join(rest)


def parse_signature(line):
    """Name, linkage, return type, fixed types, variadic flag and extensions of a define or declare line."""
    found = find_callee(line)
    if found is None:
        raise RewriteError("a function line that the rewrite does not know: %s" % line.strip())
    start, end = found
    head = tokens(line[:start])
    close = matching(line, end)
    params = split_top(line[end + 1:close - 1])
    variadic = bool(params) and params[-1] == "..."
    args = [parse_arg(p) for p in (params[:-1] if variadic else params)]
    types = [ty for ty, _, _ in args]
    extensions = [next((a for a in attrs if a in ("signext", "zeroext")), None) for _, attrs, _ in args]
    return unquote(line[start:end]), head[1:-1], head[-1], types, variadic, extensions


def module_functions(text):
    """{name: (linkage, return type, parameter types, variadic, defined, extensions)} of a module."""
    out = {}
    for line in text.split("\n"):
        if line.startswith("define ") or line.startswith("declare "):
            name, linkage, ret, types, variadic, extensions = parse_signature(line)
            if name.startswith("llvm."):
                continue
            out[name] = (linkage, ret, types, variadic, line.startswith("define "), extensions)
    return out


LOCAL_LINKAGE = {"internal", "private", "available_externally"}


def definition_entries(text):
    """External definitions for gamedefs.py. Omit the extension list if no parameter has one."""
    out = {}
    for name, (linkage, ret, types, variadic, defined, extensions) in module_functions(text).items():
        if defined and LOCAL_LINKAGE.isdisjoint(linkage):
            out[name] = {"ret": ret, "params": types, "variadic": variadic}
            if any(extensions):
                out[name]["extensions"] = extensions
    return out


APPLE_ARM64 = ("arm64-apple-", "aarch64-apple-", "arm64e-apple-")


def target_triple(text):
    m = re.search(r'^target triple = "([^"]*)"', text, re.M)
    return m.group(1) if m else ""


def target_abi(text):
    """(integer argument registers, variadic tail on the stack) of the module's target triple."""
    triple = target_triple(text)
    if triple.startswith("x86_64-") and "-windows" not in triple:
        return 6, False   # System V: rdi, rsi, rdx, rcx, r8, r9. A variadic tail takes registers as fixed arguments
    if triple.startswith(APPLE_ARM64):
        return 8, True    # Apple arm64: x0 to x7. A variadic tail goes on the stack, one 8-byte slot per argument
    raise RewriteError("the high mode has no stack-argument rule (R4) for the target %r" % triple)


INT_TYPE = re.compile(r'^i(\d+)$')
FP_TYPE = re.compile(r'^(?:half|float|double|x86_fp80|fp128|<\d+ x (?:i\d+|half|float|double|ptr)>|'
                     r'\[\d+ x (?:float|double)\])$')
INT_ARRAY = re.compile(r'^\[(\d+) x i(?:64|32)\]$')


def arg_places(args, abi, fixed):
    """For each argument (type, attributes, value): "reg" for an integer register, "stack" for an integer or pointer
    on the stack, "fp" for a float or vector, "memory" for a struct copy on the stack. Raises RewriteError on a form
    that it cannot place."""
    regs, tail_on_stack = abi
    places = []
    for k, (ty, attrs, _) in enumerate(args):
        names = {a.split("(")[0] for a in attrs}
        if FP_TYPE.match(ty):
            places.append("fp")
            continue
        if "byval" in names:
            if regs == 8:
                raise RewriteError("a byval argument on arm64 (Clang passes a copy by address there)")
            places.append("memory")
            continue
        if "sret" in names:
            if regs == 6:     # x86-64 passes the result address in rdi; arm64 in x8, which is not an argument register
                regs -= 1
            places.append("reg")
            continue
        n = 1
        m, a = INT_TYPE.match(ty), INT_ARRAY.match(ty)
        if m and int(m.group(1)) <= 64 or ty == "ptr":
            n = 1
        elif a and abi[0] == 8 and int(a.group(1)) <= 2:
            n = int(a.group(1))
        else:
            raise RewriteError("an argument of type %s that the stack-argument rule (R4) cannot place" % ty)
        if tail_on_stack and k >= fixed:
            places.append("stack")
        elif regs >= n:
            regs -= n
            places.append("reg")
        else:
            regs = 0
            places.append("stack")
    return places


def high_constant(ty, value, number, line, h):
    """The constant of an inttoptr from ty as H + its low 32 bits, or 0."""
    v = int(value)
    w = int_width(ty)
    if w > 64:
        raise RewriteError("line %d: inttoptr from %s: %s" % (number, ty, line.strip()))
    if w == 64 and not -(1 << 31) <= v < (1 << 32):
        raise RewriteError("line %d: a pointer constant out of the 32-bit range: %s" % (number, line.strip()))
    low = v & ((1 << min(w, 32)) - 1)
    return h + low if low else 0


def window_lines(indent, name, value64, h):
    """IR that gives %name.p = H + the low 32 bits of the i64 value64, and NULL for 0 (R1, R3)."""
    return ["%s%s.t = trunc i64 %s to i32" % (indent, name, value64),
            "%s%s.z = zext i32 %s.t to i64" % (indent, name, name),
            "%s%s.o = or i64 %s.z, %d" % (indent, name, name, h),
            "%s%s.c = icmp eq i64 %s.z, 0" % (indent, name, name),
            "%s%s.q = inttoptr i64 %s.o to ptr" % (indent, name, name),
            "%s%s.p = select i1 %s.c, ptr null, ptr %s.q" % (indent, name, name, name)]


def high_pointers(text, h):
    """R1: the IR with each inttoptr giving H + the low 32 bits of its operand (0 gives NULL), and the number of
    conversions rewritten. Raises RewriteError on a form of inttoptr that it does not know."""
    lines = text.split("\n")
    out = []
    count = 0
    all_defs = function_defs(lines)
    for number, line in enumerate(lines, 1):
        defs = all_defs[number - 1]
        if "inttoptr" not in line:
            out.append(line)
            continue
        total = len(INTTOPTR_ANY.findall(line))
        m = INTTOPTR_INST.match(line)
        if m and m["val"].startswith("%"):
            ty, val, indent = m["ty"], m["val"], m["indent"]
            w = int_width(ty)
            name = "%%hp.%d" % count
            if w > 64:
                raise RewriteError("line %d: inttoptr from %s: %s" % (number, ty, line.strip()))
            if w == 64:
                z = ZEXT32.match(defs.get(val, ""))
                why = None if z and int(z.group(1)) <= 32 else chain_error(val, defs)
                if why:
                    raise RewriteError("line %d: the operand of an inttoptr is not a chain of add, sub, mul, and, or, xor "
                                       "and shl over 32-bit extensions and constants, so its truncation to 32 bits can "
                                       "differ from the N64's value. It has %s: %s" % (number, why, line.strip()))
                wide = val
            else:
                out.append("%s%s.w = zext %s %s to i64" % (indent, name, ty, val))
                wide = name + ".w"
            body = window_lines(indent, name, wide, h)
            out += body[:-1]
            out.append("%s%s = select i1 %s.c, ptr null, ptr %s.q%s" % (indent, m["dst"], name, name, m["tail"]))
            count += 1
            continue
        found = 0
        if m:  # an instruction with a constant operand
            value = high_constant(m["ty"], m["val"], number, line, h)
            line = "%s%s = inttoptr i64 %d to ptr%s" % (m["indent"], m["dst"], value, m["tail"])
            count += 1
            found += 1

        def fix(c):
            nonlocal count, found
            found += 1
            count += 1
            value = high_constant(c["ty"], c["val"], number, line, h)
            return "inttoptr (i64 %d to ptr)" % value if value else "null"
        line = INTTOPTR_CONST.sub(fix, line)
        if found != total:
            raise RewriteError("line %d: a form of inttoptr that the rewrite does not know: %s" % (number, line.strip()))
        out.append(line)
    result = "\n".join(out)
    check_high_pointers(result, h)
    return result, count


HIGH_OR = re.compile(r'^or i64 %h[pr]\.\d+\.z, (\d+)$')


def check_high_pointers(text, h):
    """Raises RewriteError if an inttoptr of the rewritten IR can give a pointer outside the window at H."""
    lines = text.split("\n")
    all_defs = function_defs(lines)
    for number, line in enumerate(lines, 1):
        if "inttoptr" not in line:
            continue
        defs = all_defs[number - 1]
        m = INTTOPTR_INST.match(line)
        if m and m["val"].startswith("%"):
            o = HIGH_OR.match(defs.get(m["val"], ""))
            if m["ty"] == "i64" and o and int(o.group(1)) == h:
                continue
            raise RewriteError("line %d: inttoptr left after the rewrite: %s" % (number, line.strip()))
        constants = [(m["ty"], m["val"])] if m else []
        constants += [(c["ty"], c["val"]) for c in INTTOPTR_CONST.finditer(line)]
        for ty, value in constants:
            v = int(value)
            if ty != "i64" or not (v == 0 or h <= v < h + (1 << 32)):
                raise RewriteError("line %d: a pointer constant left after the rewrite: %s" % (number, line.strip()))


CALL_START = re.compile(r'^(?P<indent>\s*)(?:(?P<dst>%[-\w.$]+) = )?(?P<call>(?:tail |musttail |notail )?call )')


def high_calls(text, table, h):
    """R2 to R5, R8 and R9: the IR with i32 arguments adjusted, and the pointer results of indirect calls tested
    against the image range. Returns (IR, counts by HIGH_KEYS)."""
    counts = dict.fromkeys(HIGH_KEYS + INFO_KEYS, 0)
    functions = module_functions(text)
    apple_arm64 = target_triple(text).startswith(APPLE_ARM64)
    abi = None
    out = []
    serial = 0
    for number, line in enumerate(text.split("\n"), 1):
        m = CALL_START.match(line)
        if not m:
            out.append(line)
            continue
        rest = line[m.end():]
        found = find_callee(rest)
        if found is None:
            if re.match(r'(?:[^"]*\s)?asm\s', rest):
                out.append(line)
                continue
            raise RewriteError("line %d: a call that the rewrite does not know: %s" % (number, line.strip()))
        start, end = found
        callee = rest[start:end]
        if callee.startswith("@llvm."):
            out.append(line)
            continue
        head = tokens(rest[:start])
        fty = head.pop() if head and head[-1].startswith("(") else None
        if not head:
            raise RewriteError("line %d: a call with no return type: %s" % (number, line.strip()))
        ret = head[-1]
        close = matching(rest, end)
        args = [parse_arg(a) for a in split_top(rest[end + 1:close - 1])]
        fixed_types = None
        if fty is not None:
            fixed_types = split_top(fty[1:-1])
            if fixed_types and fixed_types[-1] == "...":
                fixed_types.pop()
            else:
                raise RewriteError("line %d: a call with a function type that is not variadic: %s"
                                   % (number, line.strip()))
        fixed = len(fixed_types) if fixed_types is not None else len(args)
        indirect = callee.startswith("%")
        widen = []
        narrow = []
        if indirect:
            if any(ty == "i32" for ty, _, _ in args[:fixed]):
                abi = abi or target_abi(text)
                places = arg_places(args, abi, fixed)
                for k, (ty, _, _) in enumerate(args[:fixed]):
                    if ty != "i32":
                        continue
                    if places[k] == "reg":
                        widen.append(k)
                    else:
                        counts["r4_stack_kept"] += 1
            definition = None
        else:
            name = unquote(callee)
            local = functions.get(name)
            if local and local[4]:
                definition = {"params": local[2], "ret": local[1], "variadic": local[3], "extensions": local[5]}
            else:
                definition = table.get(name)
            if definition:
                params = definition["params"]
                widen = [k for k, (ty, _, _) in enumerate(args) if k < len(params) and params[k] == "ptr" and ty == "i32"]
                if apple_arm64 and name in R9_CALLEES and (not local or LOCAL_LINKAGE.isdisjoint(local[0])):
                    narrow = [k for k, param in enumerate(params[:fixed])
                              if param in ("i8", "i16") and args[k][0] == "i32"]
                if ret == "ptr" and definition["ret"] != "ptr":
                    counts["info_direct_result_not_pointer"] += 1
            if widen:
                abi = abi or target_abi(text)
                places = arg_places(args, abi, fixed)
                prototyped = local is not None and not local[4] and bool(local[2] or not local[3])
                for k in widen:
                    if places[k] == "stack":
                        counts["r4_stack_widened"] += 1
                    if prototyped:
                        counts["r5_arguments"] += 1
        tail_start = fixed
        if definition and definition["variadic"]:
            tail_start = min(tail_start, len(definition["params"]))
        tail = [k for k in range(tail_start, len(args)) if args[k][0] == "i32" and k not in widen]
        counts["r8_tail_arguments"] += len(tail)
        result_test = indirect and ret == "ptr" and m["dst"] is not None
        if not widen and not tail and not narrow and not result_test:
            out.append(line)
            continue
        indent = m["indent"]
        parts = split_top(rest[end + 1:close - 1])
        for k in narrow:
            _, attrs, value = args[k]
            extensions = definition.get("extensions", [])
            if len(extensions) != len(params) or extensions[k] not in ("signext", "zeroext"):
                raise RewriteError(f"line {number}: missing extension for {callee} argument {k + 1}")
            if any(a != "noundef" for a in attrs):
                raise RewriteError(f"line {number}: unexpected attributes for {callee} argument {k + 1}: {attrs}")
            temp = f"%hn.{serial}"
            serial += 1
            out.append(f"{indent}{temp} = trunc i32 {value} to {params[k]}")
            parts[k] = " ".join([params[k]] + attrs + [extensions[k], temp])
            if fixed_types is not None:
                fixed_types[k] = params[k]
            counts["r9_narrow_arguments"] += 1
        for k in widen + tail:
            ty, attrs, value = args[k]
            if [a for a in attrs if a != "noundef"]:
                raise RewriteError("line %d: argument %d has attributes that an i64 cannot take: %s"
                                   % (number, k + 1, line.strip()))
            if re.fullmatch(r"-?\d+", value):
                low = int(value) & 0xFFFFFFFF
                wide = str(h + low) if low else "0"
            else:
                name = "%%hc.%d" % serial
                serial += 1
                out.append("%s%s.z = zext i32 %s to i64" % (indent, name, value))
                out.append("%s%s.o = or i64 %s.z, %d" % (indent, name, name, h))
                out.append("%s%s.c = icmp eq i32 %s, 0" % (indent, name, value))
                out.append("%s%s.v = select i1 %s.c, i64 0, i64 %s.o" % (indent, name, name, name))
                wide = name + ".v"
            parts[k] = " ".join(["i64"] + attrs + [wide])
            if fixed_types is not None and k < len(fixed_types):
                fixed_types[k] = "i64"
            counts["r2_arguments"] += k not in tail
        if fixed_types is not None:
            head.append("(" + ", ".join(fixed_types + ["..."]) + ")")
        dst = m["dst"]
        if result_test:
            name = "%%hr.%d" % serial
            serial += 1
            dst = name + ".r"
        out.append("%s%s%s%s %s(%s)%s" % (indent, dst + " = " if dst else "", m["call"], " ".join(head), callee,
                                         ", ".join(parts), rest[close:]))
        if result_test:
            counts["r3_results"] += 1
            out.append("%s%s.i = ptrtoint ptr %s.r to i64" % (indent, name, name))
            for var, sym in (("s", IMAGE_RANGE[0]), ("e", IMAGE_RANGE[1])):
                out.append("%s%s.%sp = load ptr, ptr @%s" % (indent, name, var, sym))
                out.append("%s%s.%s = ptrtoint ptr %s.%sp to i64" % (indent, name, var, name, var))
            out.append("%s%s.a = icmp uge i64 %s.i, %s.s" % (indent, name, name, name))
            out.append("%s%s.b = icmp ult i64 %s.i, %s.e" % (indent, name, name, name))
            out.append("%s%s.k = and i1 %s.a, %s.b" % (indent, name, name, name))
            out += window_lines(indent, name, name + ".i", h)
            out.append("%s%s = select i1 %s.k, ptr %s.r, ptr %s.p" % (indent, m["dst"], name, name, name))
    result = "\n".join(out)
    if counts["r3_results"]:
        for sym in IMAGE_RANGE:
            if not re.search(r"^@%s = " % sym, result, re.M):
                result += "\n@%s = external global ptr\n" % sym
    check_high_pointers(result, h)
    return result, counts


def check_table(text, table):
    """Raises RewriteError if a definition of this module is not in the table, or differs from its entry: the table is
    stale or incomplete, and R2 would miss the calls of that function in other objects."""
    for name, entry in definition_entries(text).items():
        if name not in table:
            raise RewriteError("the definition table has no entry for %s, which this object defines: the table is "
                               "stale, build it again" % name)
        if table[name] != entry:
            raise RewriteError("the definition table differs from the definition of %s (%s against %s): the table is "
                               "stale, build it again" % (name, table[name], entry))


# The plain 64-bit build with the table (--zext-pointers --defs=FILE): rule R2 of the high mode at direct calls, with
# H = 0. A caller that sees a function
# through a declaration with no prototype, an implicit one, or a prototype that disagrees with the definition passes
# an i32 where the definition takes a pointer. At -m64 the callee reads 64 bits, and the top half of a 32-bit argument
# is undefined: on the stack, -O0 stores only 4 of the 8 bytes (the 3 calls of particle_spawnSteamParticle in blood.c).
# So at each direct call where the definition (in the module, or else in the table) takes a pointer, an i32 argument
# goes as `zext i32 V to i64`, and a constant as its low 32 bits. The same goes for an i32 passed to the size_t size of
# memcpy (SIZE_PARAMETERS), which is the N64's unsigned 32-bit size. Indirect calls, variadic tails and calls of
# functions that the table does not hold (port and library functions) do not change. Rules R1, R3 and R8 exist only to
# add H, so this mode has none of them. The count goes to OUT.argzext, and idoconvcheck.py compares the total of a
# 64-bit tree with the key call_arg_zexts of port/idoconv.txt.
SIZE_PARAMETERS = {("memcpy", 2)}   # (function, index of a size_t parameter)


def zext_calls(text, table):
    """R2 with H = 0 on the IR of one game object: (IR, the number of i32 arguments zero-extended)."""
    functions = module_functions(text)
    out = []
    count = 0
    for number, line in enumerate(text.split("\n"), 1):
        m = CALL_START.match(line)
        if not m:
            out.append(line)
            continue
        rest = line[m.end():]
        found = find_callee(rest)
        if found is None:
            if re.match(r'(?:[^"]*\s)?asm\s', rest):
                out.append(line)
                continue
            raise RewriteError("line %d: a call that the rewrite does not know: %s" % (number, line.strip()))
        start, end = found
        callee = rest[start:end]
        if callee.startswith("%") or callee.startswith("@llvm."):
            out.append(line)
            continue
        name = unquote(callee)
        local = functions.get(name)
        definition = {"params": local[2]} if local and local[4] else table.get(name)
        if not definition:
            out.append(line)
            continue
        params = definition["params"]
        close = matching(rest, end)
        parts = split_top(rest[end + 1:close - 1])
        args = [parse_arg(a) for a in parts]
        widen = [k for k, (ty, _, _) in enumerate(args) if k < len(params) and ty == "i32" and
                 (params[k] == "ptr" or params[k] == "i64" and (name, k) in SIZE_PARAMETERS)]
        if not widen:
            out.append(line)
            continue
        head = tokens(rest[:start])
        fixed_types = None
        if head and head[-1].startswith("("):
            fixed_types = split_top(head.pop()[1:-1])
            if not fixed_types or fixed_types[-1] != "...":
                raise RewriteError("line %d: a call with a function type that is not variadic: %s"
                                   % (number, line.strip()))
            fixed_types.pop()
        indent = m["indent"]
        for k in widen:
            ty, attrs, value = args[k]
            if [a for a in attrs if a != "noundef"]:
                raise RewriteError("line %d: argument %d has attributes that an i64 cannot take: %s"
                                   % (number, k + 1, line.strip()))
            if re.fullmatch(r"-?\d+", value):
                wide = str(int(value) & 0xFFFFFFFF)
            else:
                wide = "%%az.%d" % count
                out.append("%s%s = zext i32 %s to i64" % (indent, wide, value))
            parts[k] = " ".join(["i64"] + attrs + [wide])
            if fixed_types is not None and k < len(fixed_types):
                fixed_types[k] = "i64"
            count += 1
        if fixed_types is not None:
            head.append("(" + ", ".join(fixed_types + ["..."]) + ")")
        out.append("%s%s%s%s %s(%s)%s" % (indent, m["dst"] + " = " if m["dst"] else "", m["call"], " ".join(head),
                                         callee, ", ".join(parts), rest[close:]))
    return "\n".join(out), count


def zext_rewrite(text, table):
    """R2 with H = 0 on the IR of one game object, after the check of the table: (IR, count)."""
    check_table(text, table)
    return zext_calls(text, table)


def high_rewrite(text, table, h):
    """R1 to R5, R8 and R9 on the IR of one game object: (IR, counts by HIGH_KEYS)."""
    check_table(text, table)
    text, conversions = high_pointers(text, h)
    text, counts = high_calls(text, table, h)
    counts["r1_conversions"] = conversions
    return text, counts


def split_command(args):
    """(output, source) of a compile of one C file to one object, or None."""
    if "-c" not in args or args.count("-o") != 1:
        return None
    i = args.index("-o")
    if i + 1 >= len(args):
        return None
    out = args[i + 1]
    options_with_value = {"-o", "-MT", "-MF", "-MQ", "-x", "-include", "-isystem", "-iquote", "-I", "-D", "-U",
                          "-Xclang", "-arch", "-target"}
    sources = []
    skip = False
    for a in args:
        if skip:
            skip = False
            continue
        if a in options_with_value:
            skip = True
            continue
        if not a.startswith("-") and a.endswith(".c"):
            sources.append(a)
    # A Windows build (phase 7) names its objects .obj.
    if len(sources) != 1 or not out.endswith((".o", ".obj")):
        return None
    return out, sources[0]


def run(cmd):
    result = subprocess.run(cmd)
    if result.returncode != 0:
        sys.exit(result.returncode)


def parse_high(options):
    """(H, table) of the options --high-pointers=H and --defs=FILE, or None without them."""
    given = dict(o.split("=", 1) for o in options if "=" in o)
    if set(given) != {"--high-pointers", "--defs"} or len(options) != 2:
        sys.exit("idorewrite.py: the high mode takes --high-pointers=H and --defs=FILE, got %s" % " ".join(options))
    h = int(given["--high-pointers"], 0)
    if h <= 0 or h % (1 << 32) or h >= (1 << 47):
        sys.exit("idorewrite.py: H must be a multiple of 4 GB above 0 and below 2^47, got %#x" % h)
    with open(given["--defs"]) as f:
        table = json.load(f)["functions"]
    return h, table


def main(argv):
    pointers = len(argv) > 1 and argv[1] == "--zext-pointers"
    calls = None
    if pointers:
        argv = argv[:1] + argv[2:]
        if len(argv) > 1 and argv[1].startswith("--defs="):
            with open(argv[1].split("=", 1)[1]) as f:
                calls = json.load(f)["functions"]
            argv = argv[:1] + argv[2:]
    high = None
    if len(argv) > 1 and argv[1].startswith("--high-pointers="):
        options = [a for a in argv[1:3] if a.startswith("--")]
        high = parse_high(options)
        if pointers:
            sys.exit("idorewrite.py: --zext-pointers and the high mode exclude each other")
        argv = argv[:1] + argv[1 + len(options):]
    if len(argv) < 2:
        sys.exit("usage: idorewrite.py [--zext-pointers [--defs=FILE] | --high-pointers=H --defs=FILE] COMPILER ARG...")
    cc, args = argv[1], argv[2:]
    split = split_command(args)
    if split is None:
        os.execvp(cc, [cc] + args)
    out, source = split
    ll, rewritten = out + ".ido.ll", out + ".ido-rewritten.ll"
    front = []
    i = 0
    while i < len(args):
        a = args[i]
        if a == "-c":
            front += ["-S", "-emit-llvm", "-Xclang", "-disable-llvm-passes"]
        elif a == "-o":
            front += ["-o", ll]
            i += 1
        else:
            front.append(a)
        i += 1
    run([cc] + front)
    try:
        with open(ll) as f:
            text, count = rewrite(f.read())
        if pointers:
            text, zexts = zext_pointers(text)
        if calls is not None:
            text, argzexts = zext_rewrite(text, calls)
        if high:
            text, high_counts = high_rewrite(text, high[1], high[0])
    except RewriteError as e:
        sys.exit("idorewrite.py: %s: %s" % (source, e))
    with open(rewritten, "w") as f:
        f.write(text)
    back = []
    i = 0
    while i < len(args):
        a = args[i]
        if a in ("-MT", "-MF", "-MQ", "-o"):
            i += 2
            continue
        if a in ("-MD", "-MMD", "-c") or a == source:
            i += 1
            continue
        back.append(a)
        i += 1
    run([cc] + back + ["-Wno-unused-command-line-argument", "-c", "-x", "ir", rewritten, "-o", out])
    with open(out + ".ido", "w") as f:
        f.write("%d\n" % count)
    if pointers:
        with open(out + ".zext", "w") as f:
            f.write("%d\n" % zexts)
    if calls is not None:
        with open(out + ".argzext", "w") as f:
            f.write("%d\n" % argzexts)
    if high:
        with open(out + ".high", "w") as f:
            f.write("".join("%s %d\n" % (k, high_counts[k]) for k in HIGH_KEYS + INFO_KEYS))
    os.remove(ll)
    os.remove(rewritten)


if __name__ == "__main__":
    main(sys.argv)
