#!/usr/bin/env python3
"""Compare Apple arm64 stack arguments in the game's LLVM IR before and after the high rewrite.

    python3 port/tools/applecheck.py port/build/cmake-clang-release64

Use a Linux Clang Release build with PORT_64BIT=ON. No SDK, link or game run.
See port/docs/research/apple-stack.md for the scope and the results.
"""
import argparse
import re
import subprocess
import tempfile
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from functools import cache
from pathlib import Path

import gamedefs
import idoconvcheck
import idorewrite as rw

TARGET = "arm64-apple-macos11"
H = 0x100100000000
# Apple arm64 already uses an 8-byte long double.
X86 = {"-m64", "-msse2", "-mfpmath=sse", "-malign-double", "-mlong-double-64"}
LAYOUT = {"port/banklayout.h", "port/bloodlayout.h", "port/savelayout.h"}
SIZE = {"i8": 1, "i16": 2, "i32": 4, "i64": 8, "ptr": 8, "float": 4, "double": 8}
PULSES = ("particle_spawnPulse", "particle_spawnSoundPulse")
STEAM = "particle_spawnSteamParticle"
JITTER = "particle_spawnJitterParticle"
SPRITE = "particle_newSpriteEmitter"
IMPACT = "particle_spawnImpactMark"
STYLE = "particle_newStyleParticle"
COUNTS = Path(__file__).resolve().parents[1] / "tests" / "apple-counts.txt"
# The ten calls whose stack arguments differ under the Apple ABI (port/docs/research/apple-stack.md), and the blood.c
# controls.
# Use the IR line tables for line numbers, so an edit above a call does not hide it.
SITES = {
    ("areaemitter.c", JITTER): 1,
    ("scenery.c", SPRITE): 1,
    ("smokeemitter.c", SPRITE): 1,
    ("sprayobjects.c", SPRITE): 1,
    ("seqevents.c", SPRITE): 1,
    ("modelburst.c", STYLE): 1,
    ("followeffects.c", IMPACT): 1,
    ("sightbeam.c", IMPACT): 3,
    ("blood.c", STEAM): 3,
    ("blood.c", "spawn"): 1,
}


@dataclass
class Site:
    source: str
    line: int
    name: str
    rule: str
    issues: list
    sent: list
    incoming: list


def compile_ir(clang, tmp, item):
    index, (directory, command, source) = item
    if "-DPORT_64BIT=1" not in command or "-nostdinc" not in command:
        raise SystemExit(f"{source} needs the 64-bit game compile command with -nostdinc")
    args = [clang, "-target", TARGET, f"-DPORT_H={H:#x}ull", "-gline-tables-only"]
    # The Linux layout headers only assign data to ELF sections. Mach-O rejects their names.
    flags = iter(command[1:])
    for flag in flags:
        if flag == "-include":
            header = next(flags)
            if header not in LAYOUT:
                args.extend([flag, header])
        elif flag not in X86 and not flag.startswith("-DPORT_H="):
            args.append(flag)
    ll = tmp / f"{index}.ll"
    run(gamedefs.front_end(args, str(ll), str(ll.with_suffix(".d"))), cwd=directory)
    return Path(source).name, ll, rw.definition_entries(ll.read_text())


def run(command, **kwargs):
    result = subprocess.run(command, text=True, capture_output=True, **kwargs)
    if result.returncode:
        raise SystemExit(result.stderr)
    return result.stdout


@cache
def places(clang, types):
    """Ask the backend where each fixed scalar argument arrives, independently of rw.arg_places.

    Compile one leaf per parameter. Returning just that parameter gives a stack load,
    a register move, or a bare ret for the first register of each class. No frame.
    """
    if not set(types) <= SIZE.keys():
        raise SystemExit(f"Unsupported signature {types}")
    params = ", ".join(types)
    ir = "\n".join(f"define {ty} @arg{i}({params}) {{ ret {ty} %{i} }}" for i, ty in enumerate(types))
    asm = run([clang, "-target", TARGET, "-S", "-O1", "-x", "ir", "-", "-o", "-"], input=ir)
    locations = []
    for i, ty in enumerate(types):
        body = re.search(rf"^_arg{i}:(.*?)^\s*ret\b", asm, re.M | re.S)
        if not body:
            raise SystemExit(f"No return for argument {i + 1} of {types}")
        code = " ".join(re.sub(r";.*", "", body[1]).split())
        load = re.fullmatch(r"ldr[bhs]* [wxsd]0, \[sp(?:, #(\d+))?\]", code)
        move = re.fullmatch(r"f?mov [wxsd]0, [wxsd]([0-7])", code)
        if load:
            locations.append(int(load[1] or 0))
        elif move or not code:
            bank = "v" if ty in ("float", "double") else "x"
            locations.append(bank + (move[1] if move else "0"))
        else:
            raise SystemExit(f"Unknown instruction for argument {i + 1} of {types}: {code}")
    return locations


def function_lines(text):
    function = None
    for line in text.splitlines():
        if line.startswith("define "):
            function = rw.parse_signature(line)[0]
        yield function, line


def calls(text):
    """Fixed calls with enough scalar arguments to reach the stack on Apple arm64."""
    for function, line in function_lines(text):
        if line.count(",") < 8 or not rw.CALL_START.match(line):
            continue
        found = rw.find_callee(line)
        if not found:
            continue
        start, end = found
        target = line[start:end]
        if target.startswith("@llvm.") or "..." in line[:start]:
            continue
        args = rw.split_top(line[end + 1:rw.matching(line, end) - 1])
        if len(args) > 8:
            yield function, target, [rw.parse_arg(a) for a in args], line


def check_narrow(site, fn, old, args, params, extensions, truncations):
    """Check the value and extension too. A wrong sign can leave every offset unchanged."""
    narrow = []
    for i, (ty, attrs, value) in enumerate(old):
        if ty != "i32" or params[i] not in ("i8", "i16"):
            continue
        narrow.append(i)
        width, actual_attrs, temp = args[i]
        if (width != params[i] or len(extensions) != len(params) or extensions[i] not in ("signext", "zeroext")
                or actual_attrs != attrs + [extensions[i]] or truncations.get((fn, temp)) != (value, width)):
            raise SystemExit(f"{site}: R9 failed at argument {i + 1}")
    if not narrow:
        raise SystemExit(f"{site}: no narrow arguments for R9")
    return narrow


def check_rule(site, fn, name, old, args, params, sent, incoming, extensions, truncations):
    changed = [i for i, (a, b) in enumerate(zip(old, args, strict=True)) if a != b]
    if name == "spawn":
        if changed != [8] or (old[8][0], old[8][2], args[8][0], args[8][2], sent[8]) != (
                "i32", "255", "i64", str(H + 255), "x6") or (args[13][0], sent[13]) != ("i32", 4):
            raise SystemExit(f"{site}: R4 failed for the pulse call")
        return "R4 keeps 14 as i32"
    rules = []
    narrow = []
    if name in (JITTER, SPRITE, STYLE, IMPACT):
        narrow = check_narrow(site, fn, old, args, params, extensions, truncations)
        rules.append(f"R9 narrows {len(narrow)}")
    if name in (STEAM, JITTER):
        i, reg = (11, "x7") if name == STEAM else (4, "x4")
        if (old[i][0], old[i][2], args[i][0], args[i][2], params[i], sent[i], incoming[i]) != (
                "i32", "0", "i64", "0", "ptr", reg, reg):
            raise SystemExit(f"{site}: R5 failed at argument {i + 1}")
        changed.remove(i)
        rules.insert(0, f"R5 widens {i + 1} in {reg}")
    if changed != narrow:
        raise SystemExit(f"{site}: unexpected argument change at {name}")
    return ", ".join(rules)


def compare(clang, source, before, after, table):
    """Report shifted arguments and reads wider than the caller's store. A narrow
    read at the same offset sees the low bytes on this little-endian target.
    """
    local = rw.module_functions(after)
    lines = dict(re.findall(r"^!(\d+) = !DILocation\(line: (\d+)", after, re.M))
    truncations = {}
    for fn, line in function_lines(after):
        if "%hn." not in line:
            continue
        match = re.fullmatch(r"\s*(%hn\.\d+) = trunc i32 (.+) to (i8|i16)", line)
        if match:
            dst, src, ty = match.groups()
            truncations[fn, dst] = (src, ty)
    for old, new in zip(calls(before), calls(after), strict=True):
        fn, target, args, line = new
        if old[:2] != new[:2]:
            raise SystemExit(f"{source}: calls out of order after the rewrite")
        if target.startswith("%"):
            if fn != "blood_spawnDeathEffects":
                continue
            # The two assignments to spawn immediately before the call.
            params = tuple(table[PULSES[0]]["params"])
            if list(params) != table[PULSES[1]]["params"]:
                raise SystemExit("The two pulse definitions differ")
            name = "spawn"
        else:
            name = rw.unquote(target)
            if name in local and local[name][4]:
                params = tuple(local[name][2])
            elif name in table and not table[name]["variadic"]:
                params = tuple(table[name]["params"])
            else:
                continue
        raw = tuple(a[0] for a in old[2])
        actual = tuple(a[0] for a in args)
        listed = (source, name) in SITES
        if raw == actual == params and not listed:
            continue
        if len(params) != len(args) or len(args) != len(old[2]):
            raise SystemExit(f"{source}: wrong argument count for {name}")
        number = int(lines[re.search(r"!dbg !(\d+)", line)[1]])
        site = f"{source}:{number}"
        incoming = places(clang, params)
        sent = places(clang, actual)
        original = places(clang, raw)
        stack = [i for i, p in enumerate(incoming) if isinstance(p, int)]

        def differences(types, where):
            return [i + 1 for i, p in enumerate(incoming)
                    if p != where[i] or (i in stack and SIZE[types[i]] < SIZE[params[i]])]

        issues = differences(actual, sent)
        if listed and name not in (STEAM, "spawn"):
            if not differences(raw, original):
                raise SystemExit(f"{site}: expected a stack mismatch before R9")
        elif original != sent or differences(raw, original) != issues or any(old[2][i] != args[i] for i in stack):
            raise SystemExit(f"{site}: the rewrite changed a stack argument or its placement")
        if issues or listed:
            rule = "Other call"
            if listed:
                extensions = table.get(name, {}).get("extensions", [])
                rule = check_rule(site, fn, name, old[2], args, params, sent, incoming, extensions, truncations)
            yield Site(source, number, name, rule, issues, sent, incoming)


def direct_control(clang):
    """No real direct call on this target needs an i32 stack slot widened to a pointer."""
    params = ["i32"] * 9 + ["ptr", "i32"]
    values = ["i32 1"] * 9 + ["i32 -1", "i32 2"]
    ir = ('target triple = "arm64-apple-macosx11.0.0"\n'
          'define void @caller() {\n'
          f'  call void @callee({", ".join(values)})\n'
          '  ret void\n}\n'
          f'declare void @callee({", ".join(["i32"] * 11)})\n')
    table = rw.definition_entries(ir)
    table["callee"] = {"params": params, "ret": "void", "variadic": False}
    high, counts = rw.high_rewrite(ir, table, H)
    args = next(calls(high))[2]
    types = tuple(a[0] for a in args)
    offsets = places(clang, types)[8:]
    if (counts["r4_stack_widened"] != 1 or [a[2] for a in args[8:]] != ["1", str(H + 0xffffffff), "2"]
            or types[8:] != ("i32", "i64", "i32") or offsets != [0, 8, 16]
            or offsets != places(clang, tuple(params))[8:]):
        raise SystemExit("R4 failed the direct pointer control")
    assemble(clang, high)


def assemble(clang, ir):
    run([clang, "-target", TARGET, "-O3", "-c", "-x", "ir", "-", "-o", "/dev/null"], input=ir)


def report(rows, counts, offsets):
    print(f"R4 kept {counts['r4_stack_kept']} indirect i32 stack argument and widened "
          f"{counts['r4_stack_widened']} direct stack arguments. The direct pointer control passed.")
    print(f"R5 widened {counts['r5_arguments']} arguments at calls with prototypes.")
    print(f"R9 narrowed {counts['r9_narrow_arguments']} fixed arguments.\n")
    print("| Caller | Callee | Rewrite | Shifted arguments | First offset, caller / callee |")
    print("|---|---|---|---|---|")
    for row in sorted(rows, key=lambda r: (r.source, r.line)):
        shifted, first = "None", "Same"
        if row.issues:
            i = row.issues[0] - 1
            first = f"{row.sent[i]} / {row.incoming[i]}"
            if row.issues == list(range(i + 1, row.issues[-1] + 1)):
                shifted = f"{i + 1} to {row.issues[-1]}"
            else:
                shifted = ", ".join(map(str, row.issues))
        print(f"| {row.source}:{row.line} | {row.name} | {row.rule} | {shifted} | {first} |")
    shifted = sum(len(row.issues) for row in rows)
    print(f"\n{shifted} shifted arguments in {len(rows)} calls after the rewrite.")
    if offsets:
        for row in rows:
            print(f"{row.source}:{row.line}\n  caller {row.sent}\n  callee {row.incoming}")
    if Counter((r.source, r.name) for r in rows) != SITES:
        raise SystemExit("Missing site or additional mismatched call. Review the table.")
    if shifted:
        raise SystemExit("Stack arguments still differ after the rewrite")
    if (counts["r4_stack_kept"], counts["r4_stack_widened"], counts["r5_arguments"]) != (1, 0, 4):
        raise SystemExit("R4 or R5 coverage changed")
    if counts["r9_narrow_arguments"] != idoconvcheck.read_limit(COUNTS, "window_r9_narrow_arguments"):
        raise SystemExit("R9 coverage changed")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("build", type=Path)
    parser.add_argument("--clang", default="clang")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--offsets", action="store_true", help="Print all registers and byte offsets")
    args = parser.parse_args()
    clang = args.clang
    commands = gamedefs.game_commands(args.build)
    if not commands:
        parser.error("No game objects in compile_commands.json")
    direct_control(clang)
    counts = Counter()
    rows = []
    with tempfile.TemporaryDirectory(dir=args.build.resolve()) as tmp, ThreadPoolExecutor(args.jobs) as pool:
        modules = list(pool.map(lambda item: compile_ir(clang, Path(tmp), item), enumerate(commands)))
        table = gamedefs.merge([(src, entries) for src, _, entries in modules])

        def check(module):
            src, ll, _ = module
            before, _ = rw.rewrite(ll.read_text())
            after, totals = rw.high_rewrite(before, table, H)
            assemble(clang, after)
            return totals, list(compare(clang, src, before, after, table))

        for totals, sites in pool.map(check, modules):
            counts.update(totals)
            rows.extend(sites)
    print(run([clang, "--version"]).splitlines()[0], TARGET)
    print(f"{len(modules)} modules, {len(table)} definitions, H = {H:#x}")
    report(rows, counts, args.offsets)


if __name__ == "__main__":
    main()
