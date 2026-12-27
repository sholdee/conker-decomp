#!/usr/bin/env python3
"""Compile every US C file with 32-bit GCC and Clang and 64-bit GCC. Report warnings and failures.

    census.py [--cc gcc] [--cc clang] [--cc gcc64] [--out DIR] [-j N] [--strict] [--std STD] [--only PATH...]

The file set is the matching build's US target (conker/Makefile, VERSION=us): every .c file under
conker/src. The files under conker/src/libultra are the SDK's; they are reported in a table of their own.
Each file gets the include paths and -D flags that conker/Makefile gives it (read from the Makefile and
conker/ultralib.mk, so the census follows the matching build), with three changes:
- port/include comes first on the include path, and its PR/ultratypes.h is passed with -include
  (port/docs/building.md, "The header overlay"),
- gcc and clang use -m32. gcc64 uses -m64 and -DPORT_64BIT=1, as in port/CMakeLists.txt.
- All three targets define NATIVE_PORT and use the switches below in place of IDO's flags.
The source is not changed. Nothing is linked. Objects go to OUT/<cc>/obj/.

The switches. port/docs/adr/0010-host-c-dialect.md gives the measurements behind each one.
- -std=gnu89: the source has K&R definitions and unprototyped declarations `T f();`, and it calls such functions
  with arguments. In C23 `T f();` means `T f(void)`, and each of these calls fails. gnu89 keeps the old meaning.
- -fsigned-char: IDO's -signed. x86 has signed char already; the flag makes it explicit.
- -fno-strict-aliasing: the source reads objects through other types: cosf.c reads the bits of an f32 as an s32.
- -fno-builtin-NAME for each name in port/nobuiltin.txt: the C library functions that the game or its
  libultra defines itself. The compiler must call the game's own routine and must not fold it. The game's
  build reads the same file. The census fails when the file does not match the names of
  BUILTIN_CANDIDATES that conker/src defines, with sqrtf left out. sqrtf stays a builtin: IDO made it one
  sqrt.s instruction, and SSE's sqrtss gives the same correctly rounded result.
- -nostdinc: as the matching build. The game has its own libc headers (conker/include/libc).
- -malign-double: 8-byte members aligned to 8 bytes, as on the N64. Without it, 7 struct-size checks fail.
- -msse2 -mfpmath=sse: float maths in single precision, as the MIPS FPU does. x87 keeps extra precision.
- -ffp-contract=off: no fused multiply-add. The MIPS code rounds after each operation.
- -fno-math-errno: the game never reads errno, and sqrtf becomes one instruction.
- -fwrapv: signed overflow wraps, as with IDO's addu, and the optimizer cannot assume that it never happens.
- Clang only, -Wno-error= for incompatible-function-pointer-types and int-conversion: Clang 18 makes these
  warnings errors, even in gnu89. GCC 13 reports them as warnings, so -Wno-error= gives both compilers the
  same rule: a type mismatch is a warning that the limit counts (port/warnings_max.txt), not a stop.
  --strict leaves these switches out, to show what they change.
- Clang only, -ffp-exception-behavior=maytrap: as the build (port/docs/adr/0010). It changes code, not warnings.
- GCC only, -ftrack-macro-expansion=0: a diagnostic in a macro is reported where the macro is used, not at
  its #define, so each site counts once.
Warnings: -Wall. -Wextra is for the port's own code only: on the game it adds unused-parameter
and sign-compare warnings that say nothing about the port.

Outputs, for each compiler: OUT/<cc>/census.tsv (one row per file: set, file, status, errors, the first
error, its class, the warnings by class) and OUT/<cc>/summary.json (the totals, the failure classes, the
warnings by class: port/tools/warnlimit.py reads it). summary.json also keeps each site of
-Wincompatible-function-pointer-types with its message (function_pointer_type_sites):
port/tools/narrowretcheck.py reads them. A short table goes to stdout.
"""
import argparse
import collections
import concurrent.futures
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

PORT = Path(__file__).resolve().parent.parent
REPO = PORT.parent
CONKER = REPO / "conker"
VERSION_ID = "US"

DIALECT = ["-fsigned-char", "-fno-strict-aliasing", "-nostdinc"]
SEMANTICS = ["-malign-double", "-msse2", "-mfpmath=sse", "-ffp-contract=off", "-fno-math-errno", "-fwrapv"]
CLANG_PERMISSIVE = ["-Wno-error=incompatible-function-pointer-types", "-Wno-error=int-conversion"]
CLANG_SEMANTICS = ["-ffp-exception-behavior=maytrap"]  # as the build (port/docs/adr/0010)
TARGETS = {"gcc": ["gcc", "-m32"], "clang": ["clang", "-m32"], "gcc64": ["gcc", "-m64", "-DPORT_64BIT=1"]}
COMMON = ["-O0", "-Wall", "-DNATIVE_PORT=1"]
# C library functions that GCC and Clang treat as builtins. builtin_names() keeps those that conker/src defines.
BUILTIN_CANDIDATES = """abs acosf asinf atan2f atanf bcmp bcopy bzero ceilf cosf div expf fabsf floorf fmodf
    free labs ldiv llabs lldiv log10f logf malloc memchr memcmp memcpy memmove memset powf printf puts rand sinf
    sprintf sqrtf strcat strchr strcmp strcpy strlen strncmp strncpy strrchr strstr tanf tolower toupper
    vsprintf""".split()
KEEP_BUILTIN = {"sqrtf"}  # one correctly rounded instruction on both machines (port/docs/adr/0010)
NOBUILTIN = PORT / "nobuiltin.txt"
DIAG = {"gcc": ["-fdiagnostics-color=never", "-fno-diagnostics-show-caret", "-fdiagnostics-show-option",
                "-ftrack-macro-expansion=0"],
        "clang": ["-fno-color-diagnostics", "-fno-caret-diagnostics", "-fdiagnostics-show-option",
                  "-ferror-limit=0"]}

DIAGNOSTIC = re.compile(r"^(?P<file>[^:\s][^:]*):(?P<line>\d+):(?:(?P<col>\d+):)? (?P<kind>fatal error|error|warning): "
                        r"(?P<msg>.*?)(?: \[(?P<flag>-W[^\]]+)\])?$")

# The failure classes: the first pattern that matches an error message names its class.
ERROR_CLASSES = [
    ("missing header", r"No such file or directory|file not found"),
    ("incomplete type", r"incomplete (element )?type|undefined type|has incomplete"),
    ("MIPS-specific construct", r"\basm\b|register name|GLOBAL_ASM|glabel|__builtin_classof|invalid register"),
    ("struct size check fails on the host", r"negative width|negative size"),
    ("missing SDK function or macro", r"implicit declaration|undeclared|use of undeclared|implicitly declar"),
    ("unknown type name", r"unknown type name|expected .*type"),
    ("type conflict", r"conflicting types|redefinition|incompatible|redeclar|prototype|does not match"),
    ("argument count", r"too (many|few) arguments"),
    ("non-constant static initializer", r"not constant|not a compile-time constant|initializer element"),
    ("syntax the host does not accept", r"expected|stray|invalid|unterminated"),
]


def classify(msg):
    for name, pattern in ERROR_CLASSES:
        if re.search(pattern, msg):
            return name
    return "other"


def makefile_flags():
    """The -I and -D flags of the matching build: (game flags, ultralib flags, ultralib stems, per-file extras)."""
    text = re.sub(r"\\\n", " ", (CONKER / "Makefile").read_text())
    variables = {}
    for m in re.finditer(r"^(\w+)\s*[:+]?=\s*(.*)$", text, re.M):
        if m.group(1) in ("INCLUDE_CFLAGS", "ULTRA_CFLAGS"):
            variables[m.group(1)] = m.group(2)
    game = []
    for m in re.finditer(r"^CFLAGS\s*\+?:?=\s*(.*)$", text, re.M):
        game += [t for t in shlex.split(m.group(1)) if t.startswith("-D")]
    keep = lambda tokens: [t for t in tokens if t.startswith(("-D", "-I"))]
    expand = lambda s: s.replace("$(VERSION_ID)", VERSION_ID)

    def include_pairs(s):
        tokens = shlex.split(expand(s))
        out = []
        for i, t in enumerate(tokens):
            if t == "-I":
                out.append("-I" + tokens[i + 1])
            elif t.startswith(("-D", "-I")):
                out.append(t)
        return out

    game = [expand(t) for t in game] + include_pairs(variables["INCLUDE_CFLAGS"])
    ultra = keep(include_pairs(variables["ULTRA_CFLAGS"]))
    stems = set(re.findall(r"^\s+([\w/]+)\s*\\?$", (CONKER / "ultralib.mk").read_text(), re.M))
    extra = collections.defaultdict(list)
    for m in re.finditer(r"^\$\(BUILD_DIR\)/\$\(SRC_DIR\)/(\S+)\.c\.o: CFLAGS \+= (.*)$", text, re.M):
        extra["src/" + m.group(1) + ".c"] += keep(shlex.split(m.group(2)))
    return game, ultra, stems, extra


def file_set():
    return sorted(p.relative_to(CONKER).as_posix() for p in (CONKER / "src").rglob("*.c"))


def builtin_names(conker=CONKER):
    """The names of BUILTIN_CANDIDATES that conker/src defines: a C definition, or a label of hand-written asm."""
    defined = set()
    c_def = re.compile(r"^[A-Za-z_][\w \t*]*?\b(\w+)\s*\([^;]*$", re.M)
    asm_def = re.compile(r"^\s*(?:glabel|leaf|\.globl)\s+(\w+)", re.M)
    for path in (conker / "src").rglob("*"):
        if path.suffix in (".c", ".s"):
            defined.update((c_def if path.suffix == ".c" else asm_def).findall(path.read_text(errors="replace")))
    return sorted(defined & set(BUILTIN_CANDIDATES))


def read_nobuiltin(path=NOBUILTIN):
    """The names of port/nobuiltin.txt, in file order."""
    return [line.strip() for line in Path(path).read_text().splitlines() if line.strip() and not line.startswith("#")]


def check_nobuiltin(names, defined):
    """Failures when the list is not the defined candidates without KEEP_BUILTIN."""
    want = set(defined) - KEEP_BUILTIN
    failures = [f"{n}: in {NOBUILTIN.name}, but conker/src does not define it (or it is a kept builtin)"
                for n in sorted(set(names) - want)]
    failures += [f"{n}: conker/src defines it, but {NOBUILTIN.name} does not name it" for n in sorted(want - set(names))]
    failures += [f"{n}: named twice in {NOBUILTIN.name}" for n in sorted({n for n in names if names.count(n) > 1})]
    return failures


def command(target, rel, flags, out, opts):
    game, ultra, stems, extra = flags
    stem = rel[len("src/libultra/"):-2] if rel.startswith("src/libultra/") else None
    own = ultra if stem in stems else game
    cmd = TARGETS[target] + COMMON + ["-std=" + opts.std] + DIALECT + SEMANTICS
    cc = cmd[0]
    cmd += [f"-fno-builtin-{name}" for name in opts.builtins]
    cmd += CLANG_SEMANTICS if cc == "clang" else []
    cmd += CLANG_PERMISSIVE if cc == "clang" and not opts.strict else []
    cmd += DIAG[cc] + ["-I" + str(PORT / "include"), "-include", "PR/ultratypes.h"] + own + extra.get(rel, [])
    cmd += [] if "-D_LANGUAGE_C" in cmd else ["-D_LANGUAGE_C"]  # IDO predefines it; the Makefile passes it for the game
    return cmd + ["-c", rel, "-o", str(out)]


def run_one(cc, rel, flags, objdir, opts):
    out = objdir / (rel + ".o")
    out.parent.mkdir(parents=True, exist_ok=True)
    try:
        proc = subprocess.run(command(cc, rel, flags, out, opts), cwd=opts.root, capture_output=True, text=True,
                              timeout=300)
        output, code = proc.stderr + proc.stdout, proc.returncode
    except subprocess.TimeoutExpired:
        output, code = "", None
    errors, warnings = [], []
    for line in output.splitlines():
        m = DIAGNOSTIC.match(line)
        if not m:
            continue
        where = f"{m['file'].replace(str(opts.root) + '/', '').replace(str(REPO) + '/', '')}:{m['line']}"
        if m["kind"] == "warning":
            warnings.append((where, m["flag"] or "(no flag)", m["msg"]))
        else:
            errors.append((where, m["msg"] + (f" [{m['flag']}]" if m["flag"] else "")))
    status = "timeout" if code is None else ("compiled" if code == 0 else "failed")
    if status == "failed" and not errors:
        errors.append(("?", (output.strip().splitlines() or ["no diagnostic"])[-1]))
    return {"file": rel, "set": "libultra" if rel.startswith("src/libultra/") else "game", "status": status,
            "errors": errors, "warnings": warnings}


def summarize(rows):
    out = {}
    for which in ("game", "libultra"):
        sel = [r for r in rows if r["set"] == which]
        failed = [r for r in sel if r["status"] != "compiled"]
        first = collections.Counter(classify(r["errors"][0][1]) if r["errors"] else "timeout" for r in failed)
        sites, site_tus = {}, collections.Counter()
        for r in failed:
            for where, msg in dict.fromkeys(r["errors"]):
                sites.setdefault((where, msg), classify(msg))
                site_tus[f"{where}: {msg}"] += 1
        per_tu, wsites, implicit = collections.Counter(), set(), collections.Counter()
        for r in sel:
            for where, flag, msg in r["warnings"]:
                per_tu[flag] += 1
                wsites.add((where, flag, msg))
            # a call to an undeclared function: gnu89 accepts it, so it is a warning, not an error
            implicit.update({m.group(1) for _, flag, msg in r["warnings"] if flag == "-Wimplicit-function-declaration"
                             for m in [re.search(r"function [\u2018'](\w+)", msg)] if m})
        site_count = collections.Counter(flag for _, flag, _ in wsites)
        fpt = sorted([where, msg] for where, flag, msg in wsites if flag == "-Wincompatible-function-pointer-types")
        header_only = [r for r in failed if r["errors"] and all(w.startswith("include/") for w, _ in r["errors"])]
        out[which] = {"files": len(sel), "compiled": len(sel) - len(failed), "failed": len(failed),
                      "first_error_classes": dict(first.most_common()),
                      "error_sites": len(sites),
                      "error_site_classes": dict(collections.Counter(sites.values()).most_common()),
                      "first_errors": collections.Counter(
                          r["errors"][0][0] + ": " + r["errors"][0][1] for r in failed if r["errors"]).most_common(),
                      "all_error_sites": [[n, sites[tuple(k.split(": ", 1))], k] for k, n in site_tus.most_common()],
                      "failed_only_by_header_errors": len(header_only),
                      "implicit_functions": dict(sorted(implicit.items(), key=lambda kv: (-kv[1], kv[0]))),
                      # the limit counts unique sites (file, line, class, message): a header warning counts once,
                      # however many files include the header
                      "warnings": dict(sorted(site_count.items(), key=lambda kv: (-kv[1], kv[0]))),
                      "warnings_per_tu": dict(sorted(per_tu.items(), key=lambda kv: (-kv[1], kv[0]))),
                      "function_pointer_type_sites": fpt}
    return out


def write_tsv(path, rows):
    with open(path, "w") as f:
        f.write("set\tfile\tstatus\terrors\tfirst_error\tfirst_error_class\twarnings\twarnings_by_class\n")
        for r in rows:
            first = f"{r['errors'][0][0]}: {r['errors'][0][1]}" if r["errors"] else ""
            klass = classify(r["errors"][0][1]) if r["errors"] else ""
            counts = collections.Counter(flag for _, flag, _ in r["warnings"])
            by = ";".join(f"{k}={v}" for k, v in sorted(counts.items(), key=lambda kv: (-kv[1], kv[0])))
            f.write(f"{r['set']}\t{r['file']}\t{r['status']}\t{len(r['errors'])}\t{first}\t{klass}\t"
                    f"{len(r['warnings'])}\t{by}\n")


def main():
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("--cc", action="append", choices=TARGETS, help="default: all three targets")
    ap.add_argument("--out", type=Path, default=PORT / "build" / "census")
    ap.add_argument("-j", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--strict", action="store_true", help="leave out the Clang -Wno-error= switches")
    ap.add_argument("--std", default="gnu89", help="the C dialect (default gnu89); others are for comparison only")
    ap.add_argument("--only", nargs="+", help="these files only (paths under conker/)")
    args = ap.parse_args()
    flags = makefile_flags()
    args.out = args.out.resolve()
    args.root = CONKER
    args.builtins = read_nobuiltin()
    if problems := check_nobuiltin(args.builtins, builtin_names()):
        sys.exit("FAIL: " + NOBUILTIN.name + ":\n  " + "\n  ".join(problems))
    files = args.only or file_set()
    for cc in args.cc or TARGETS:
        outdir = args.out / cc
        if outdir.exists():
            shutil.rmtree(outdir)  # never leave an old summary.json behind a census that stops part way
        outdir.mkdir(parents=True)
        with concurrent.futures.ThreadPoolExecutor(args.j) as pool:
            rows = list(pool.map(lambda rel: run_one(cc, rel, flags, outdir / "obj", args), files))
        write_tsv(outdir / "census.tsv", rows)
        summary = summarize(rows)
        # the flags of a game file, with the checkout's path taken out: port/tools/warnlimit.py pins them
        cmd = command(cc, "FILE.c", flags, Path("FILE.o"), args)
        summary["compiler"] = subprocess.run([cmd[0], "--version"], capture_output=True, text=True).stdout.splitlines()[0]
        summary["command"] = shlex.join(cmd).replace(str(REPO), "$REPO")
        summary["builtins_off"] = list(args.builtins)
        (outdir / "summary.json").write_text(json.dumps(summary, indent=1) + "\n")
        for which in ("game", "libultra"):
            s = summary[which]
            top = ", ".join(f"{k} {v}" for k, v in list(s["warnings"].items())[:5])
            print(f"{cc:5} {which:8} files {s['files']:4}  compiled {s['compiled']:4}  failed {s['failed']:4} "
                  f"({s['failed_only_by_header_errors']} by header errors only)  error sites {s['error_sites']:3}  "
                  f"warning sites {sum(s['warnings'].values()):5}  ({top})")
            for klass, n in s["error_site_classes"].items():
                print(f"      error sites: {n:3} {klass}")
            print(f"      undeclared functions called: {len(s['implicit_functions'])}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
