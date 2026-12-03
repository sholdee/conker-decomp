#!/usr/bin/env python3
"""rename.py — central rename of exported symbols (func_XXXXXXXX / D_XXXXXXXX / any named symbol).

    rename.py FILE.tsv [--dry-run] [-m MESSAGE]

FILE.tsv has one `old<TAB>new` pair per line (# comments allowed). The whole batch is applied at once:
  1. validate: old names exist; new names are valid identifiers, unique, and unused anywhere in the tree;
  2. under the land lock: rewrite symbol_addrs.us.txt (the splat name source), replace every whole-word
     occurrence in conker/src (.c/.h/.s), conker/include, the linker symbol files, the symbol_addrs files
     of the other versions (a shared symbol keeps its US name there), the tools/ files that name symbols
     and the viewer's audio engine shims (viewer/wasm);
  3. re-run splat (regenerates asm/ with the new names), restore the auto symbol files, rebuild with make -B;
     then the same for every other version that the tree has extracted (EU: asm/eu, build/eu);
  4. commit only if the whole-ROM sha1 still matches in every version; otherwise restore everything exactly.
     The commit includes tools/accounting.tsv and viewer/src/gen, regenerated (viewer/scripts/gen.ts).

An old name may also be a tagged address name of another version, func_eu_XXXXXXXX or D_eu_XXXXXXXX:
code that only that version has. Its new name is added to that version's symbol_addrs file.
"""
import argparse, fcntl, os, re, shutil, subprocess, sys, tempfile
from pathlib import Path

COAUTHOR = os.environ.get("CONKER_COAUTHOR", "Claude Opus 5.5 <noreply@anthropic.com>")  # the commit trailer (AGENTS.md, Paths)

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mw  # noqa: E402

M, REPO = mw.MAIN, mw.REPO
SYMS = M / "symbol_addrs.us.txt"
ID = re.compile(r"^[A-Za-z_]\w*$")
# the tracked symbol files of every version (the git pathspecs that a rename may change)
SYM_FILES = sorted(str(p.relative_to(REPO)) for g in ("symbol_addrs.*.txt", "undefined_syms.*.txt", "undefined_funcs.*.txt")
                   for p in M.glob(g) if not p.name.startswith("undefined_") or "_auto" not in p.name)
ALLOW_USED = set()
TEXT_GLOBS = ["src/**/*.c", "src/**/*.h", "src/**/*.s", "include/**/*.h",
              "undefined_syms.*.txt", "undefined_funcs.*.txt",
              "undefined_syms_auto.txt", "undefined_funcs_auto.txt",
              "undefined_syms_auto.*.txt", "undefined_funcs_auto.*.txt",
              "symbol_addrs.*.txt",   # symbol_addrs.us.txt is rewritten in place by apply(); the word pass skips it
              "unmatched.*.txt"]      # a listed function (OBJECT:FUNCTION) keeps its line under its new name
LIST_FILES = sorted(str(p.relative_to(REPO)) for p in M.glob("unmatched.*.txt"))
AUTO = ("undefined_funcs_auto.txt", "undefined_syms_auto.txt") + \
    tuple(f"undefined_{k}_auto.{v}.txt" for v in mw.OTHER_VERSIONS for k in ("funcs", "syms"))
TAGGED = re.compile(r"^(?:func|D)_([a-z]+)_([0-9A-Fa-f]{8})$")   # func_eu_15041140: only that version has it


def load_pairs(path):
    pairs = []
    for line in Path(path).read_text().splitlines():
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        old, new = line.split()[:2]
        pairs.append((old, new))
    return pairs


def symbol_table():
    t = {}
    for line in SYMS.read_text().splitlines():
        m = re.match(r"\s*([A-Za-z_]\w*)\s*=\s*0x([0-9A-Fa-f]+)", line)
        if m:
            t[m.group(1)] = int(m.group(2), 16)
    return t


def address_of(name, table):
    m = re.fullmatch(r"(?:func|D)_([0-9A-Fa-f]{1,8})", name)
    if m:
        return int(m.group(1), 16)
    m = TAGGED.match(name)
    if m and m.group(1) in mw.OTHER_VERSIONS:
        return int(m.group(2), 16)
    return table.get(name)


# files under tools/ that name symbols: the hand-written asm proofs (tools/accounting.py fails if they go
# stale), the allow-list of tools/devicecheck.py (its functions and accesses; it fails on a row that matches no
# site), the dyntrace inputs and the C code it adds to test builds (a stale name stops
# tools/dyntrace/instrument.py and the level runs of tools/shifttest)
TOOL_FILES = ["tools/hasm_proofs.tsv", "tools/devicecheck_allow.tsv"] + ["tools/dyntrace/" + n for n in ("candidates.txt", "probes.tsv", "runtime.c", "warp.c")]

# the viewer's audio engine compiles conker/src C to WebAssembly (viewer/scripts/build-wasm.sh). Its shims and
# wrapper units name game symbols: viewer/wasm/audio/audiomgr_unit.c redefines five statics of audiomgr.c by
# name, and a rename that misses it breaks the bank loader with no build error (see RENAMING.md).
# viewer/scripts/build-wasm.sh checks that audiomgr.c still has those names, and the console check
# viewer/scripts/acmd-console.ts writes dyntrace probes that name symbols. The ROM's sha1 does not cover
# these files: .github/workflows/viewer.yml builds the module.
# viewer/scripts/gen.ts names the tables and functions that it copies into viewer/src/gen; main() regenerates
# viewer/src/gen after the build gate and commits it with the rename.
VIEWER_SCRIPTS = ["viewer/scripts/build-wasm.sh", "viewer/scripts/acmd-console.ts", "viewer/scripts/gen.ts"]
VIEWER_GLOBS = ["viewer/wasm/**/*.c", "viewer/wasm/**/*.h"] + VIEWER_SCRIPTS


def viewer_paths():
    """The git pathspecs of the viewer files above: only those that git tracks (a tree without the viewer has none)."""
    return [p for p in ["viewer/wasm", mw.VIEWER_GEN] + VIEWER_SCRIPTS if mw.git("ls-files", "--", p).strip()]


def files():
    out = []
    for g in TEXT_GLOBS:
        out += [p for p in M.glob(g) if p.is_file() and p != SYMS]
    # tools/ files that name symbols (asm proofs, dyntrace inputs and code): see TOOL_FILES
    out += [REPO / f for f in TOOL_FILES]
    for g in VIEWER_GLOBS:
        out += [p for p in REPO.glob(g) if p.is_file()]
    return sorted(set(p for p in out if p.is_file()))


def word_re(names):
    return re.compile(r"\b(" + "|".join(re.escape(n) for n in sorted(names, key=len, reverse=True)) + r")\b")


def validate(pairs):
    errs, table = [], symbol_table()
    olds = [o for o, _ in pairs]
    news = [n for _, n in pairs]
    if len(set(olds)) != len(olds):
        errs.append("duplicate old names in the batch")
    if len(set(news)) != len(news):
        dup = sorted({n for n in news if news.count(n) > 1})
        errs.append(f"duplicate new names: {dup}")
    for o, n in pairs:
        if not ID.match(n):
            errs.append(f"{n}: not a valid identifier")
        if address_of(o, table) is None:
            errs.append(f"{o}: no address (not func_/D_<hex> and not in symbol_addrs)")
    body = "\n".join(p.read_text(errors="replace") for p in files())
    used_new = set(word_re(news).findall(body)) if news else set()
    for n in sorted(used_new - ALLOW_USED):
        errs.append(f"{n}: already used somewhere in the tree (if only as a struct field or in comments, pass --allow-used {n})")
    seen_old = set(word_re(olds).findall(body)) if olds else set()
    missing = [o for o in olds if o not in seen_old]
    return errs, missing, table


def apply(pairs, table):
    mapping = dict(pairs)
    rx = word_re(mapping)
    changed = []
    import mvfile
    for p in files():
        s = p.read_text(errors="replace")
        t = rx.sub(lambda m: mapping[m.group(1)], s)
        if p.name.startswith("unmatched.") and t != s:
            t = mvfile.relist(t, None, None)   # sorted again
        if t != s:
            p.write_text(t)
            changed.append(p)
    # symbol_addrs: rename existing definitions in place (an appended duplicate at the same address makes
    # splat refuse the whole file), and append the names that are not listed yet
    s = SYMS.read_text()
    have = symbol_table()
    renamed = re.compile(r"^(\s*)(" + "|".join(re.escape(o) for o in mapping if o in have) + r")(\s*=)", re.M) \
        if any(o in have for o in mapping) else None
    if renamed:
        s = renamed.sub(lambda m: m.group(1) + mapping[m.group(2)] + m.group(3), s)
        SYMS.write_text(s)
        changed.append(SYMS)
    lines = []
    for o, n in pairs:
        t = TAGGED.match(o)
        if t:  # a symbol that only another version has: name it in that version's file
            vf = M / f"symbol_addrs.{t.group(1)}.txt"
            if not re.search(rf"^\s*{re.escape(n)}\s*=", vf.read_text(), re.M):
                kind = " // type:func" if o.startswith("func_") else ""
                vf.write_text(vf.read_text().rstrip("\n") + f"\n{n} = 0x{int(t.group(2), 16):08X};{kind}\n")
                changed.append(vf)
            continue
        if n in have or o in have:
            continue
        a = address_of(o, table)
        kind = " // type:func" if o.startswith("func_") else ""
        lines.append(f"{n} = 0x{a:08X};{kind}")
    if lines:
        SYMS.write_text(s.rstrip("\n") + "\n" + "\n".join(lines) + "\n")
        changed.append(SYMS)
    return changed


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("pairs")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("-m", "--message", default="")
    ap.add_argument("--allow-used", action="append", default=[],
                    help="accept a new name that already occurs (struct fields and comments are separate from globals; "
                         "a local that would capture the global changes the bytes, which the sha1 gate rejects)")
    a = ap.parse_args()
    ALLOW_USED.update(a.allow_used)
    pairs = load_pairs(a.pairs)
    with open(mw.LOCK, "a") as lk:
        fcntl.flock(lk, fcntl.LOCK_EX)
        errs, missing, table = validate(pairs)
        if missing:
            print(f"note: {len(missing)} old names do not occur in the tree (symbol_addrs entry only): {missing[:10]}")
        if errs:
            print("\n".join(errs))
            sys.exit("rename refused")
        if a.dry_run:
            print(f"ok: {len(pairs)} renames validate")
            return
        dirty = mw.git("status", "--porcelain", "--", "conker/src", "conker/include", *SYM_FILES, *LIST_FILES,
                       *TOOL_FILES, *viewer_paths()).strip()
        if dirty:
            sys.exit(f"main has uncommitted edits: {dirty}")
        tmp, orig = Path(tempfile.mkdtemp()), Path(tempfile.mkdtemp())
        for f in AUTO:
            if (M / f).exists():
                shutil.copy(M / f, orig / f)
        changed = apply(pairs, table)
        # the auto files are restored after splat (it drops entries); keep the renamed copies
        for f in AUTO:
            if (M / f).exists():
                shutil.copy(M / f, tmp / f)
        versions = mw.gated_versions()
        sp = mw.run("python3 ../tools/n64splat/split.py conker.us.yaml 2>&1", M, timeout=3600)
        splat_error = [l for l in sp.stdout.splitlines() if "error" in l.lower() or "Duplicate symbol" in l]
        for v in versions:  # each other version's asm takes its names from its own symbol_addrs file
            vs = mw.run(f"python3 ../tools/unmatched.py split {v} && python3 ../tools/n64splat/split.py "
                        f"build/{v}/split.yaml 2>&1", M, timeout=3600)
            splat_error += [l for l in vs.stdout.splitlines() if "error" in l.lower() or "Duplicate symbol" in l]
        for f in AUTO:
            if (tmp / f).exists():
                shutil.copy(tmp / f, M / f)
        for v in versions:  # the tagged names that its asm needs (filter_auto_syms adds them)
            mw.run(f"python3 ../tools/filter_auto_syms.py . --version {v} >/dev/null", M, timeout=600)
        (M / mw.BIN).unlink(missing_ok=True)
        r = mw.run("make -B -j16 2>&1", M, timeout=3600) if not splat_error else sp
        ok = not splat_error and (M / mw.BIN).exists() and mw.sha1(M / mw.BIN) == mw.INNER_SHA
        failed = "US"
        if ok:
            bad = [(v, tail) for v, good, tail in mw.gate_versions(M) if not good]
            if bad:
                ok, failed = False, ", ".join(v.upper() for v, _ in bad)
                r.stdout = bad[0][1]
        if not ok:
            errs = [l for l in r.stdout.splitlines() if "rror" in l or "undefined reference" in l][:20]
            mw.git("checkout", "--", "conker/src", "conker/include", *SYM_FILES, *LIST_FILES, *TOOL_FILES,
                   *viewer_paths())
            for f in AUTO:  # untracked: put the pre-rename copies back
                if (orig / f).exists():
                    shutil.copy(orig / f, M / f)
            mw.run("python3 ../tools/n64splat/split.py conker.us.yaml >/dev/null 2>&1", M, timeout=3600)
            mw.run("make -B -j16 2>&1", M, timeout=3600)
            mw.gate_versions(M, splat=True)
            print("\n".join(errs) or r.stdout[-2000:])
            sys.exit(f"RENAME-FAIL: ROM mismatch or build error ({failed}); everything restored")
        rels = [str(p.relative_to(REPO)) for p in changed if p.name not in AUTO]  # the auto files are gitignored
        r = subprocess.run([sys.executable, str(REPO / "tools" / "accounting.py")], capture_output=True, text=True)
        if r.returncode:
            print(r.stdout[-1500:])
            sys.exit("RENAME-FAIL: tools/accounting.py fails after the rename (tree left as is: inspect)")
        gen = mw.regen_viewer()
        if gen is None:
            sys.exit("RENAME-FAIL: viewer/scripts/gen.ts fails after the rename (tree left as is: inspect)")
        mw.git("add", *rels, "tools/accounting.tsv", *gen)
        msg = f"rename: {len(pairs)} symbols" + (f" ({a.message})" if a.message else "")
        body = "\n".join(f"{o} -> {n}" for o, n in pairs)
        mw.git("commit", "-q", "-m", msg + "\n\n" + body + "\n\nCo-Authored-By: " + COAUTHOR)
        print(f"RENAMED {len(pairs)} — {mw.git('rev-parse', '--short', 'HEAD').strip()}")


if __name__ == "__main__":
    main()
