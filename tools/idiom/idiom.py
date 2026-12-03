#!/usr/bin/env python3
"""idiom.py - the idiom stage: try the IDO idioms as source rewrites before the permuter.

For a function whose structure matches and whose residue is registers, stack slots, order or a delay slot
(tools/MATCHING.md, "Idiom stage"), it applies every rewrite rule (tools/idiom/rules.py, rules/rewrite.yml)
at every match site, builds each variant alone with the object's flags, and scores it with decomp-permuter's
scorer (stack diffs on). The rules write natural C only, so a low score needs no clean-up of the kind
permuter output needs. A zero is still only a candidate:
  - build the whole object (`idiom.py object`), because a form can change a later function of the file;
  - gate it with `cw.py check`;
  - judge it against CONTRIBUTING.md, "Code that exists only to match", and tools/CASTS.md.

    idiom.py target OBJECT FUNC SRC.c [--version debug]
        make $CONKER_WS/idiom/targets/FUNC (base.c, target.o, compile.sh, settings.toml) from a full C file
        that holds the form to start from (your workspace's file). The directory also works for the permuter.
    idiom.py run FUNC|DIR [-j 8] [--budget 2500] [--all-rules] [--rules a,b] [--targeted-only]
        results in $CONKER_WS/idiom/runs/FUNC: summary.json, results.jsonl (every variant), best.c, best.diff,
        zero-NN.c, zero-NN.diff
        The run first prints the closest precedents of the residue (tools/idiom/index.py) and tries the rules that
        matched them; --precedents-only stops there, --no-precedents skips the lookup. --rules and --targeted-only
        also limit the precedents' rules.
    idiom.py asmdiff FUNC|DIR [FORM.c]   the asm rows of the target that differ from a form (default: best.c)
    idiom.py object WORKSPACE OBJECT [--version debug]
        build one object of a cw/mw workspace and name the functions whose code differs from the main tree's
        build of that object (which builds the ROM's bytes), relocations ignored. Seconds, not a full gate.
    idiom.py layout FUNC|OBJECT [SRC.c] [--versions us,eu,debug] [--func F] [-j 4] [--budget 6000]
                    [--exhaustive 2000] [--target-only]
        the file-level rule (layout.py): the place of the file's initialized data definitions between functions.
        Builds each layout of SRC.c (the whole file, every #if arm) for each version, keeps only layouts whose
        data digest is the start form's (data symbols, section bytes and relocations, function order), and
        compares every function of the object with the main tree's build. A zero must also have the main tree's
        code with every relocated immediate (IDO writes no symbol for a static: the offsets show where it is). FUNC names a target of `idiom.py target` (it knows its object and file).
        Every layout when there are at most --exhaustive of them, else a first round and a beam; --target-only
        counts only the places up to --func.
        Results in $CONKER_WS/idiom/layout/NAME: summary.json, results.jsonl, best.c, best.diff, zero-NN.c, zero-NN.diff
    idiom.py sites FUNC|DIR [--show RULE] [--all-rules]    match counts per rule; the variants of one rule
    idiom.py rules                                         every rule, its symptoms and whether it runs by default

Nothing here writes into the repository: targets, runs and scratch files are under $CONKER_WS/idiom.
Needs ast-grep (pinned: tools/idiom/README.md) on the host, the toolchain container, and a clone of
decomp-permuter (tools/decomp-permuter or $CONKER_PERMUTER) for its scorer.
"""
import argparse
import collections
import difflib
import hashlib
import json
import os
import re
import shutil
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
sys.path.insert(0, str(HERE))
import rules  # noqa: E402
from rules import Variant, apply_edits, overlap  # noqa: E402,F401


def mw():
    """tools/mw.py, imported when a command needs the container or $CONKER_WS (not for rule work)."""
    sys.path.insert(0, str(REPO / "tools"))
    import mw as _mw
    return _mw


def crun(cmd, cwd, timeout=3600):
    """Run a command in the toolchain container; its output."""
    p = mw().run(cmd, cwd, timeout=timeout)
    return (p.stdout or "") + (getattr(p, "stderr", "") or "")


def idiom_ws():
    return mw().WS_ROOT / "idiom"


def permuter_env():
    return f"CONKER_PERMUTER={os.environ['CONKER_PERMUTER']} " if os.environ.get("CONKER_PERMUTER") else ""


def target_dir(arg):
    """A target directory from a path or from a function name ($CONKER_WS/idiom/targets/FUNC)."""
    p = Path(arg)
    if not (p / "base.c").exists():
        p = idiom_ws() / "targets" / arg
    if not (p / "base.c").exists():
        sys.exit(f"{arg}: no target directory (idiom.py target OBJECT FUNC SRC.c makes one)")
    p = p.resolve()
    m = re.search(r'func_name\s*=\s*"([^"]+)"', (p / "settings.toml").read_text()) if (p / "settings.toml").exists() else None
    return p, (m.group(1) if m else p.name)


# ----------------------------------------------------------------------------- the function and its file
def find_def(src, func):
    """(start, end) of the last definition of func in src, by text (prototype-style or K&R)."""
    best = None
    for m in re.finditer(r"\b%s\s*\(" % re.escape(func), src):
        i, d = m.end() - 1, 0
        while i < len(src):
            if src[i] == "(":
                d += 1
            elif src[i] == ")":
                d -= 1
                if d == 0:
                    break
            i += 1
        rest = src[i + 1:i + 400].lstrip()
        if not rest or rest[0] in ";,)=":
            continue
        b = src.find("{", i)
        if b < 0:
            continue
        if ";" in src[i:b] and not re.match(r"\s*([A-Za-z_][\w\s\*]*[\w\*\[\]]\s*;\s*)+$", src[i + 1:b], re.S):
            continue
        j, d = b, 0
        while j < len(src):
            if src[j] == "{":
                d += 1
            elif src[j] == "}":
                d -= 1
                if d == 0:
                    break
            j += 1
        best = (src.rfind("\n", 0, m.start()) + 1, j + 1)
    return best


def strip_defs(src):
    """src with every top-level function body removed: a prototype-style definition becomes a prototype, a K&R
    definition an unprototyped declaration. A text scan, because tree-sitter misses some K&R definitions."""
    out, pos, i, n, depth = [], 0, 0, len(src), 0
    while i < n:
        c = src[i]
        if c in "\"'":
            j = i + 1
            while j < n and src[j] != c:
                j += 2 if src[j] == "\\" else 1
            i = j + 1
            continue
        if c == "{":
            if depth == 0:
                lo = max(pos, i - 4000)
                m = re.search(r"\)\s*((?:[A-Za-z_][\w\s\*,\[\]]*;\s*)*)$", src[lo:i])
                if m:
                    j, d = i, 0
                    while j < n:
                        if src[j] == "{":
                            d += 1
                        elif src[j] == "}":
                            d -= 1
                            if d == 0:
                                break
                        elif src[j] in "\"'":
                            q = src[j]
                            j += 1
                            while j < n and src[j] != q:
                                j += 2 if src[j] == "\\" else 1
                        j += 1
                    close = lo + m.start()
                    if m.group(1).strip():  # K&R: drop the parameter list too
                        k, d = close, 0
                        while k >= 0:
                            if src[k] == ")":
                                d += 1
                            elif src[k] == "(":
                                d -= 1
                                if d == 0:
                                    break
                            k -= 1
                        out.append(src[pos:k] + "();" + "\n" * src[k:j + 1].count("\n"))
                    else:
                        out.append(src[pos:close + 1] + ";" + "\n" * src[close + 1:j + 1].count("\n"))
                    pos = i = j + 1
                    continue
            depth += 1
        elif c == "}":
            depth -= 1
        i += 1
    out.append(src[pos:])
    return "".join(out)


def load_target(tdir, func):
    """(prefix, function text): base.c up to the function with the other bodies stripped, and the function."""
    src = (tdir / "base.c").read_bytes().decode("latin-1")
    tgt = find_def(src, func)
    if tgt is None:
        sys.exit(f"{func}: no definition in {tdir}/base.c")
    return strip_defs(src[:tgt[0]]), src[tgt[0]:tgt[1]]


def symptoms_of(bd):
    s = set()
    for key, name in (("frame", "frame"), ("stack", "stack"), ("regalloc", "regalloc"), ("reorder", "reorder"),
                      ("ins", "insdel"), ("dele", "insdel"), ("branch", "branch"), ("likely", "branch")):
        if bd.get(key):
            s.add(name)
    return s


def fdiff(a, b):
    return "".join(difflib.unified_diff(a.splitlines(True), b.splitlines(True), "base", "variant", n=1))


# ----------------------------------------------------------------------------- run
class Run:
    def __init__(self, tdir, func, out, jobs, budget):
        self.tdir, self.func, self.out, self.jobs, self.budget = tdir, func, out, jobs, budget
        out.mkdir(parents=True, exist_ok=True)
        self.tmp = out / "tmp"
        self.tmp.mkdir(exist_ok=True)
        self.prefix, self.base = load_target(tdir, func)
        self.ctx = dict(prefix=self.prefix, out=out, tmp=self.tmp, crun=crun)
        self.cache, self.compiles, self.batch_no = {}, 0, 0
        self.log = open(out / "results.jsonl", "w")

    def score_texts(self, texts):
        """Scores of function texts ({score, raw, hash, bd} each), built and scored in the container."""
        key = lambda t: hashlib.sha1(t.encode("latin-1")).hexdigest()  # noqa: E731
        todo = {}
        for t in texts:
            if key(t) not in self.cache:
                todo[key(t)] = t
        if todo:
            self.batch_no += 1
            vdir = self.out / f"batch{self.batch_no}"
            if vdir.exists():
                shutil.rmtree(vdir)
            vdir.mkdir()
            for h, t in todo.items():
                (vdir / f"{h}.c").write_text(self.prefix + t + "\n", encoding="latin-1")
            res = vdir.with_suffix(".jsonl")
            o = crun(f"{permuter_env()}python3 {HERE}/worker.py score {self.tdir} {vdir} {res} -j {self.jobs}", self.out)
            if not res.exists():
                sys.exit(f"the score worker failed: {o[-2000:]}")
            for line in res.read_text().splitlines():
                r = json.loads(line)
                self.cache[r["name"][:-2]] = r
            self.compiles += len(todo)
            shutil.rmtree(vdir)
            res.unlink()
        return [self.cache[key(t)] for t in texts]


def cmd_run(a):
    t0 = time.time()
    tdir, func = target_dir(a.target)
    got = rules.astgrep_version()
    if got != rules.ASTGREP_VERSION:
        print(f"warning: ast-grep {got}, the rules were written for {rules.ASTGREP_VERSION} (tools/idiom/README.md)")
    out = Path(a.out) if a.out else idiom_ws() / "runs" / func
    R = Run(tdir, func, out, a.jobs, a.budget)
    meta = rules.all_rules()
    enabled = rules.enabled_rules(meta, a.all_rules, set(a.rules.split(",")) if a.rules else None)
    if a.rules and enabled & rules.file_rules():
        print(f"[{func}] {', '.join(sorted(enabled & rules.file_rules()))}: file-level, `run` does not run them: "
              f"use `idiom.py layout {func}`")
        enabled -= rules.file_rules()
        if not enabled:
            return 1
    base_r = R.score_texts([R.base])[0]
    if base_r.get("score") is None:
        sys.exit(f"the base form does not build: {base_r.get('err')}")
    base_score = base_r["score"]
    sym = symptoms_of(base_r["bd"])
    if a.targeted_only:
        enabled = {k for k in enabled if set(meta[k]["symptoms"]) & sym}
    print(f"[{func}] base score {base_score} (permuter score {base_r['raw']})  {base_r['bd']}  symptoms {sorted(sym)}")
    if base_score == 0:
        print(f"[{func}] the function alone matches. If it differs in its object, earlier functions of the file carry "
              f"state into it: try `idiom.py layout {func}` (tools/idiom/README.md, \"The file-level rule\")")
    summary = dict(func=func, target=str(tdir), base=base_score, base_raw=base_r["raw"], base_bd=base_r["bd"],
                   symptoms=sorted(sym), levels=[], zeros=[])
    # the precedent index: which recorded case does this residue look like, and which rules matched it?
    first = []
    if not a.no_precedents and base_score > 0:
        import index
        toks, _ = index.target_signature(tdir, func)
        hits = index.closest(toks, index.load_index(index.local_index()), 5, skip=func)
        index.print_hits(func, hits)
        # a precedent's rule runs even when it is off by default, but never against --rules or --targeted-only
        allowed = enabled if (a.rules or a.targeted_only) else set(meta)
        first = [r for r in index.precedent_rules(hits) if r in allowed]
        whole = [r for r in first if r in rules.file_rules()]
        if whole:
            print(f"[{func}] a close precedent was matched by {', '.join(whole)}, a file-level rule: "
                  f"run `idiom.py layout {func}` too (it scores the whole object)")
            first = [r for r in first if r not in whole]
        summary["signature"] = toks
        summary["precedents"] = [dict(function=e["function"], score=round(s, 1), outcome=e["outcome"], rules=e.get("rules", []),
                                      where=e.get("where", [])) for s, e in hits]
        if a.precedents_only:
            if first:
                enabled = set(first)
            else:
                print(f"[{func}] no close precedent was matched by a rule that may run: running every enabled rule")
    stats = collections.defaultdict(lambda: dict(sites=0, built=0, improved=0, best_delta=0, changed=0, zero=0))
    best = dict(score=base_score, raw=base_r["raw"], text=R.base, chain=[])
    zeros = []

    def evaluate(parent_text, parent_score, parent_chain, variants, level, parent_hash):
        nonlocal best
        texts, keep = [], []
        for v in variants:
            t = apply_edits(parent_text, v.edits)
            if t is not None and t != parent_text:
                texts.append(t)
                keep.append(v)
        rows = []
        for v, t, r in zip(keep, texts, R.score_texts(texts)):
            st = stats[v.rule]
            sc = r.get("score")
            row = dict(level=level, rule=v.rule, site=v.site, note=v.note, score=sc, raw=r.get("raw"), hash=r.get("hash"),
                       parent=parent_score, chain=parent_chain + [f"{v.rule}@{v.site}"],
                       cls=meta.get(v.rule, {}).get("cls", "natural"), t=round(time.time() - t0, 1))
            R.log.write(json.dumps(row) + "\n")
            if level == 1:
                st["sites"] += 1
            if sc is None:
                continue
            if level == 1:
                st["built"] += 1
                st["changed"] += r.get("hash") != parent_hash
                if sc < parent_score:
                    st["improved"] += 1
                    st["best_delta"] = max(st["best_delta"], parent_score - sc)
                st["zero"] += sc == 0
            rows.append((sc, v, t, r, row))
            if sc < best["score"]:
                best = dict(score=sc, raw=r.get("raw"), text=t, chain=row["chain"], t=row["t"])
            if sc == 0:
                zeros.append(dict(chain=row["chain"], text=t, note=v.note, t=row["t"], cls=row["cls"], raw=r.get("raw")))
        R.log.flush()
        return rows

    # level 1: every enabled rule at every match site
    _, vs = rules.gen_variants(R.base, R.ctx, enabled | set(first))
    print(f"[{func}] level 1: {len(vs)} variants of {len(set(v.rule for v in vs))} rules")
    rows1 = []
    if first:  # the rules of the closest solved precedents go first: their result is on screen in seconds
        rows1 = evaluate(R.base, base_score, [], [v for v in vs if v.rule in first], 1, base_r.get("hash"))
        pbest = min([r[0] for r in rows1], default=base_score)
        print(f"[{func}] precedent rules ({', '.join(first)}): {len(rows1)} variants -> best {pbest} ({time.time() - t0:.0f} s)")
        summary["levels"].append(dict(level="precedent-rules", rules=first, variants=len(rows1), best=pbest, t=round(time.time() - t0, 1)))
    rows1 += evaluate(R.base, base_score, [], [v for v in vs if v.rule not in first], 1, base_r.get("hash"))
    l1_best = min([r[0] for r in rows1], default=base_score)
    summary["levels"].append(dict(level=1, variants=len(vs), best=l1_best, t=round(time.time() - t0, 1)))
    print(f"[{func}] level 1 best {l1_best} ({time.time() - t0:.0f} s, {R.compiles} compiles)")

    # pairs: non-overlapping edits of the best level-1 forms with different code, and every pair of scope moves
    if best["score"] > 0 and R.compiles < R.budget:
        seen, cand = set(), []
        for sc, v, t, r, row in sorted(rows1, key=lambda x: x[0]):
            if r["hash"] in seen or r["hash"] == base_r.get("hash"):
                continue
            seen.add(r["hash"])
            cand.append(v)
            if len(cand) >= a.pair_k:
                break
        fam = [v for v in vs if v.rule in ("decl-scope.sink", "decl-scope.hoist")]
        pairs, done = [], set()
        for group, same_site_ok in ((cand, True), (fam, False)):
            for i in range(len(group)):
                for j in range(i + 1, len(group)):
                    x, y = group[i], group[j]
                    k = (x.rule, x.site, y.rule, y.site)
                    if k in done or overlap(x.edits, y.edits):
                        continue
                    if not same_site_ok and x.site.split("->")[0] == y.site.split("->")[0]:
                        continue
                    done.add(k)
                    pairs.append(Variant(f"{x.rule}+{y.rule}", f"{x.site}+{y.site}", x.edits + y.edits, f"{x.note} ; {y.note}"))
        pairs = pairs[:max(0, R.budget - R.compiles)]
        rows2 = evaluate(R.base, base_score, [], pairs, 2, base_r.get("hash"))
        pbest = min([r[0] for r in rows2], default=None)
        summary["levels"].append(dict(level="pairs", variants=len(pairs), best=pbest, t=round(time.time() - t0, 1)))
        print(f"[{func}] pairs: {len(pairs)} -> best {pbest} ({time.time() - t0:.0f} s)")

    # beam: scan the best forms again and apply every rule again
    frontier, depth, seen_h = sorted(rows1, key=lambda x: x[0]), 2, {base_r.get("hash")}
    while best["score"] > 0 and R.compiles < R.budget and depth <= a.depth:
        improving = any(sc < row["parent"] for sc, v, t, r, row in frontier)
        beam = []
        for sc, v, t, r, row in frontier:
            if (improving and sc >= row["parent"]) or r["hash"] in seen_h:
                continue  # with no improving form, go on from the best forms that changed the code
            seen_h.add(r["hash"])
            beam.append((sc, t, row["chain"], r["hash"]))
            if len(beam) >= a.beam:
                break
        if not beam:
            break
        nxt = []
        for sc, t, chain, h in beam:
            if R.compiles >= R.budget:
                break
            _, vs2 = rules.gen_variants(t, R.ctx, enabled)
            nxt += evaluate(t, sc, chain, vs2[:max(0, R.budget - R.compiles)], depth, h)
        nbest = min([r[0] for r in nxt], default=None)
        summary["levels"].append(dict(level=f"beam-{depth}", variants=len(nxt), best=nbest, t=round(time.time() - t0, 1)))
        print(f"[{func}] beam depth {depth}: {len(nxt)} -> best {nbest} ({time.time() - t0:.0f} s)")
        frontier, depth = sorted(nxt, key=lambda x: x[0]), depth + 1

    (out / "base-function.c").write_text(R.base + "\n", encoding="latin-1")
    (out / "best.c").write_text(best["text"] + "\n", encoding="latin-1")
    (out / "best.diff").write_text(fdiff(R.base, best["text"]))
    for old in list(out.glob("zero-*.c")) + list(out.glob("zero-*.diff")):
        old.unlink()
    seen_t = set()
    for z in zeros:
        if z["text"] in seen_t or len(seen_t) >= 40:
            continue
        seen_t.add(z["text"])
        name = f"zero-{len(seen_t):02d}"
        (out / f"{name}.c").write_text(z["text"] + "\n", encoding="latin-1")
        (out / f"{name}.diff").write_text("# " + " ; ".join(z["chain"]) + "\n" + fdiff(R.base, z["text"]))
        summary["zeros"].append(dict(file=name, chain=z["chain"], t=z["t"], cls=z["cls"], raw=z["raw"], note=z["note"]))
    summary.update(best=best["score"], best_raw=best["raw"], best_chain=best["chain"], best_t=best.get("t"), l1_best=l1_best,
                   compiles=R.compiles, wall=round(time.time() - t0, 1), n_zero=len(seen_t), rules=dict(sorted(stats.items())))
    (out / "summary.json").write_text(json.dumps(summary, indent=1))
    R.log.close()
    shutil.rmtree(R.tmp, ignore_errors=True)
    print(f"[{func}] base {base_score} -> best {best['score']} via {best['chain'] or 'nothing'}; {len(seen_t)} zero forms; "
          f"{R.compiles} compiles, {time.time() - t0:.0f} s; results in {out}")
    if seen_t:
        print(f"[{func}] a zero is a candidate: read {out}/zero-01.diff, build the whole object (idiom.py object), "
              "gate it with cw.py check, and judge it (tools/MATCHING.md, \"Idiom stage\")")


# ----------------------------------------------------------------------------- sites, rules
def cmd_sites(a):
    tdir, func = target_dir(a.target)
    tmp = idiom_ws() / "runs" / "_sites"
    tmp.mkdir(parents=True, exist_ok=True)
    prefix, base = load_target(tdir, func)
    meta = rules.all_rules()
    _, vs = rules.gen_variants(base, dict(prefix=prefix, out=tmp, tmp=tmp, crun=crun), rules.enabled_rules(meta, a.all_rules))
    for k, n in sorted(collections.Counter(v.rule for v in vs).items()):
        print(f"{n:5d}  {k}")
    print(f"{len(vs):5d}  total")
    for v in vs:
        if a.show and v.rule.startswith(a.show):
            print("----", v.rule, v.site, v.note)
            print(fdiff(base, apply_edits(base, v.edits) or base))


def cmd_rules(a):
    meta = rules.all_rules()
    whole = rules.file_rules()
    for k, v in meta.items():
        cls = "" if v["cls"] == "natural" else f"  [{v['cls']}]"
        state = "lay" if k in whole else "on " if v["default"] else "off"
        print(f"{state}  {k:32s} {','.join(v['symptoms']):36s} {v['kind']}{cls}")
    print(f"{len(meta)} rules: {sum(v['default'] for k, v in meta.items() if k not in whole)} on by default in `run`, "
          f"{len(whole)} (lay) only in `layout`")


# ----------------------------------------------------------------------------- target
def make_flags(obj):
    """The Makefile's per-object compiler flags (OPT_FLAGS, OLIMIT, LOOP_UNROLL, MIPSBIT) for object OBJ."""
    import fnmatch
    mk = (REPO / "conker" / "Makefile").read_text()
    val = {}
    for name in ("OPT_FLAGS", "OLIMIT", "LOOP_UNROLL", "MIPSBIT"):
        m = re.search(r"^%s\s*:?=\s*(.*)$" % name, mk, re.M)
        val[name] = m.group(1).strip() if m else ""
        for pat, v in re.findall(r"^\$\(BUILD_DIR\)/\$\(SRC_DIR\)/(\S+?):\s*%s\s*:=\s*(.*)$" % name, mk, re.M):
            if fnmatch.fnmatch(obj + ".c.o", pat.replace("%", "*")):
                val[name] = v.strip()
    return " ".join(v for v in (val["OPT_FLAGS"], val["OLIMIT"], val["LOOP_UNROLL"], val["MIPSBIT"]) if v)


CPP = ("cpp -P -undef -nostdinc -D__sgi -D_MIPS_SIM=1 -D_ABIO32=1 -D__mips=1 -D_LANGUAGE_C -D_FINALROM -DF3DEX_GBI_2 "
       "-D_MIPS_SZLONG=32 -DVERSION=VERSION_{V} -I . -I include -I include/2.0L -I include/2.0L/PR -I include/libc "
       "-I src/libultra/os -I src/libultra/audio -I src/libultra/io -I src -I src/{dir}/ {src} 2>/dev/null | grep -v '^# ' > {out}")
CC = ("/opt/ido/5.3/cc -c -32 -G 0 -Xcpluscomm -signed -nostdinc -non_shared -Wab,-r4300_mul -D_LANGUAGE_C -D_FINALROM "
      "-DF3DEX_GBI_2 -D_MIPS_SZLONG=32 -woff 649,838 -w {flags} -o \"$3\" \"$1\"")


def cmd_target(a):
    m = mw()
    conker = m.MAIN
    v = a.version
    asm = conker / "asm" / (f"{v}/matchings" if v != "us" else "matchings") / a.object / f"{a.func}.s"
    if not asm.exists():
        sys.exit(f"{asm}: no asm of {a.func} for {v} (run that version's extract; US has asm only for listed functions)")
    src = Path(a.src).resolve()
    d = idiom_ws() / "targets" / a.func
    d.mkdir(parents=True, exist_ok=True)
    if a.object.startswith("libultra/"):
        print("warning: libultra objects have their own flags (ULTRA_CFLAGS); check compile.sh")
    crun(CPP.format(V=v.upper(), dir=str(Path(a.object).parent), src=src, out=d / "base.c"), conker)
    if not (d / "base.c").exists() or find_def((d / "base.c").read_text(encoding="latin-1"), a.func) is None:
        sys.exit(f"cpp gave no definition of {a.func} from {src}")
    (d / "compile.sh").write_text("#!/bin/bash\n" + CC.format(flags=make_flags(a.object)) + "\n")
    (d / "meta.json").write_text(json.dumps(dict(object=a.object, func=a.func, src=str(src), version=v)) + "\n")
    (d / "compile.sh").chmod(0o755)
    # settings.toml makes the directory a decomp-permuter directory too (stack-slot residue: no pad variables)
    (d / "settings.toml").write_text(f'compiler_type = "ido"\nfunc_name = "{a.func}"\n[weight_overrides]\nperm_pad_var_decl = 0\n')
    # a label that splat made global inside the function becomes local: the scorer cannot read a branch to a symbol
    body = re.sub(r"^\s*glabel (\.L\w+)\s*$", r"\1:", asm.read_text(), flags=re.M)
    (d / "target.s").write_text('.include "macro.inc"\n.set noat\n.set noreorder\n.set gp=64\n.section .text\n' + body)
    o = crun(f"mips-linux-gnu-as -EB -mtune=vr4300 -march=vr4300 -mabi=32 -no-pad-sections -I include -I asm/{v} "
             f"-o {d}/target.o {d}/target.s 2>&1", conker)
    if not (d / "target.o").exists():
        sys.exit(f"as failed: {o[-1500:]}")
    print(f"{d}: base.c ({a.func} of {src.name}, {v}), target.o, compile.sh")
    print(f"next: python3 tools/idiom/idiom.py run {a.func}")


# ----------------------------------------------------------------------------- asmdiff, object
def cmd_asmdiff(a):
    tdir, func = target_dir(a.target)
    out = idiom_ws() / "runs" / func
    out.mkdir(parents=True, exist_ok=True)
    form = Path(a.form) if a.form else out / "best.c"
    prefix, base = load_target(tdir, func)
    text = form.read_text(encoding="latin-1") if form.exists() else base
    (out / "_asmdiff.c").write_text(prefix + text + "\n", encoding="latin-1")
    o = crun(f"{permuter_env()}python3 {HERE}/worker.py rows {tdir} {out}/_asmdiff.c", out)
    (out / "_asmdiff.c").unlink()
    try:
        r = json.loads(o[o.index("{"):])
    except ValueError:
        sys.exit(o[-2000:])
    tgt, cand = r["target"], r["cand"]
    print(f"score {r['score']} (permuter score {r['raw']}); target {len(tgt)} rows, form {len(cand)} rows; left = target")
    for tag, i1, i2, j1, j2 in r["ops"]:
        if tag == "equal":
            for k in range(i2 - i1):
                if tgt[i1 + k] != cand[j1 + k]:
                    print(f"{i1 + k:4d} r  {tgt[i1 + k].expandtabs(8):42s} | {cand[j1 + k].expandtabs(8)}")
        else:
            for k in range(i1, i2):
                print(f"{k:4d} <  {tgt[k].expandtabs(8):42s} |")
            for k in range(j1, j2):
                print(f"     >  {'':42s} | {cand[k].expandtabs(8)}")


def split_functions(dis, mask=True):
    """{function: [rows]} of an `objdump -dr --no-show-raw-insn` text, in a form that two builds of the same code
    share: branch targets relative to the function, the immediate of a relocated instruction masked (asm names
    an address by its own symbol where C has section + offset), labels inside a function and trailing nops dropped.
    mask=False keeps the immediate and adds the relocation's type and symbol to the row: two C builds of one
    layout then give the same rows only when every relocated address is the same (a static's offset in .data)."""
    out, cur, start = collections.OrderedDict(), None, 0
    for line in dis.splitlines():
        m = re.match(r"^([0-9a-f]+) <([^>]+)>:$", line)
        if m:
            if not m.group(2).startswith("."):
                cur, start = out.setdefault(m.group(2), []), int(m.group(1), 16)
            continue
        if cur is None:
            continue
        r = re.match(r"^\s*[0-9a-f]+: (R_MIPS_\w+)\s+(\S+)", line)
        if r and not mask:
            if cur:
                cur[-1] += f" ~{r.group(1)} {r.group(2)}"
            continue
        if r:
            if cur:
                row = cur[-1]
                row = re.sub(r"^(jal?)\t.*$", r"\1\tR", row)
                row = re.sub(r"-?\d+\(", "R(", row)
                cur[-1] = re.sub(r",-?(0x)?[0-9a-f]+$", ",R", row)
            continue
        m = re.match(r"^\s*[0-9a-f]+:\s+(.*)$", line)
        if m:
            cur.append(re.sub(r"\b([0-9a-f]+) <[^>]+>", lambda t: f"@{int(t.group(1), 16) - start:+#x}", m.group(1)))
    for rows in out.values():
        while rows and rows[-1] == "nop":
            rows.pop()
    return out


def cmd_object(a):
    m = mw()
    wc = m.WS_ROOT / a.workspace / "conker"
    if not wc.exists():
        sys.exit(f"{wc}: no such workspace")
    v, obj = a.version, a.object
    b = "build" if v == "us" else f"build/{v}"
    o = f"{b}/src/{obj}.c.o"
    gen = f"python3 ../tools/unmatched.py gen {v} {obj} >/dev/null 2>&1; " if v != "us" else ""
    log = crun(f"{gen}python3 ../tools/unmatched.py stamps {v} >/dev/null 2>&1; make VERSION={v} {o} 2>&1 | tail -15", wc)
    if not (wc / o).exists():
        sys.exit(f"the object did not build:\n{log}")
    dis = "mips-linux-gnu-objdump -dr --no-show-raw-insn -j .text "
    mine = split_functions(crun(dis + o, wc))
    ref = split_functions(crun(dis + o, m.MAIN))
    if not ref:
        sys.exit(f"{m.MAIN / o}: the main tree has no build of this object for {v}")
    bad = 0
    for f in ref:
        x, y = mine.get(f), ref[f]
        if x is None:
            print(f"  {f}: not in the workspace's object")
            bad += 1
        elif x != y:
            n = sum(1 for t in difflib.SequenceMatcher(None, x, y, autojunk=False).get_opcodes() if t[0] != "equal")
            print(f"  {f}: differs ({len(x)} rows, main {len(y)}; {n} places)")
            bad += 1
    for f in mine:
        if f not in ref:
            print(f"  {f}: only in the workspace's object")
    print(f"{obj} ({v}): " + (f"{bad} functions differ from the main tree's build" if bad else
                              "the code of every function equals the main tree's build (not a gate: run cw.py check)"))
    return 1 if bad else 0


# ----------------------------------------------------------------------------- layout (the file-level rule)
LAYOUT_CC = ("/opt/ido/5.3/cc -c -32 -G 0 -Xcpluscomm -signed -nostdinc -non_shared -Wab,-r4300_mul -D_LANGUAGE_C "
             "-D_FINALROM -DF3DEX_GBI_2 -D_MIPS_SZLONG=32 -DVERSION=VERSION_{V} -woff 649,838 -w {inc} {flags}")
LAYOUT_INC = (".", "include", "include/2.0L", "include/2.0L/PR", "include/libc", "src/libultra/os", "src/libultra/audio",
              "src/libultra/io", "src")


def ref_object(conker, v, obj):
    """The main tree's build of the object for version v: the ROM's bytes for a matched version."""
    return conker / ("build" if v == "us" else f"build/{v}") / "src" / f"{obj}.c.o"


class Layouts:
    """Builds forms of one C file for several versions in the container (worker.py objects) and scores them."""

    def __init__(self, obj, conker, versions, out, jobs):
        self.obj, self.conker, self.versions, self.out, self.jobs = obj, conker, versions, out, jobs
        self.tmp = out / "tmp"
        shutil.rmtree(self.tmp, ignore_errors=True)   # nothing of an earlier run can be read as a result
        self.tmp.mkdir(parents=True)
        inc = " ".join(f"-I {conker / i}" for i in LAYOUT_INC + (f"src/{Path(obj).parent}",))
        self.cc = {v: LAYOUT_CC.format(V=v.upper(), inc=inc, flags=make_flags(obj)) for v in versions}
        self.batch, self.compiles = 0, 0

    def build(self, texts):
        """{name: {version: result}} for {name: file text}; a result is the worker's JSON line."""
        self.batch += 1
        jobs = []
        for name, text in texts.items():
            d = self.tmp / name
            f = d / "src" / f"{self.obj}.c"
            f.parent.mkdir(parents=True, exist_ok=True)
            f.write_text(text, encoding="latin-1")
            for v in self.versions:
                jobs.append(dict(name=name, version=v, dir=str(d), obj=f"{v}.o", ref=str(ref_object(self.conker, v, self.obj)),
                                 cmd=f"{self.cc[v]} -o {v}.o src/{self.obj}.c"))
        jf, rf = self.tmp / f"jobs{self.batch}.json", self.tmp / f"res{self.batch}.jsonl"
        jf.write_text(json.dumps(jobs))
        o = crun(f"python3 {HERE}/worker.py objects {jf} {rf} -j {self.jobs}", self.out)
        if not rf.exists():
            sys.exit(f"the object worker failed: {o[-2000:]}")
        res = collections.defaultdict(dict)
        for line in rf.read_text().splitlines():
            r = json.loads(line)
            res[r["name"]][r["version"]] = r
        for name in texts:
            shutil.rmtree(self.tmp / name, ignore_errors=True)
        jf.unlink()
        rf.unlink()
        self.compiles += len(jobs)
        return res


def layout_score(res, base):
    """(total rows or None, why): None when a version does not build or its data is not the start form's, and for
    a zero whose code with relocated immediates is not the main tree's in some version."""
    total = 0
    for v, b in base.items():
        r = res.get(v)
        if r is None or "err" in r:
            return None, f"{v} does not build: {(r or {}).get('err', '')[:200]}"
        if r["data"] != b["data"]:
            return None, f"{v}: the data moves"
        total += r["rows"]
    if total == 0:
        for v in base:
            if res[v].get("full"):
                return None, f"{v}: relocated immediates differ from the main tree's build in {', '.join(res[v]['full'][:3])}"
    return total, ""


def cmd_layout(a):
    import layout
    m = mw()
    if a.src:
        obj, src, func = a.target, Path(a.src).resolve(), a.func
    else:
        tdir, func = target_dir(a.target)
        if not (tdir / "meta.json").exists():
            sys.exit(f"{tdir}: no meta.json (made by `idiom.py target` since the file-level rule): give OBJECT and SRC.c")
        meta = json.loads((tdir / "meta.json").read_text())
        obj, src, func = meta["object"], Path(meta["src"]), a.func or meta["func"]
    versions = a.versions.split(",")
    for v in versions:
        if not ref_object(m.MAIN, v, obj).exists():
            sys.exit(f"{ref_object(m.MAIN, v, obj)}: no build of the object for {v} in the main tree")
    text = src.read_bytes().decode("latin-1")
    F = layout.File(text)
    if a.target_only and func not in [f.name for f in F.funcs]:
        sys.exit(f"{func}: not a function of {src} (as layout.py reads it): --target-only needs one")
    t0 = time.time()
    out = Path(a.out) if a.out else idiom_ws() / "layout" / (func or Path(obj).name)
    out.mkdir(parents=True, exist_ok=True)
    L = Layouts(obj, m.MAIN, versions, out, a.jobs)
    movable = [d for d in F.data if F.units.get(d.s) is not None]
    print(f"[{obj}] {len(F.funcs)} functions, {len(F.data)} initialized definitions ({len(movable)} may move): "
          + ", ".join(F.name(d) for d in movable))
    base = L.build({"base": text})["base"]
    for v in versions:
        if "err" in base.get(v, {"err": "no result"}):
            sys.exit(f"the start form does not build for {v}: {base.get(v, {}).get('err')}")
    base_total = sum(base[v]["rows"] for v in versions)

    def show(res, label):
        parts = []
        for v in versions:
            d = res[v]["diff"]
            mark = f" ({func} {d.get(func, 0)})" if func else ""
            parts.append(f"{v} {res[v]['rows']} rows in {len(d)} functions{mark}")
        print(f"[{obj}] {label}: " + "; ".join(parts))

    show(base, "start form")
    log = open(out / "results.jsonl", "w")
    rows, seen = [], {F.counts({})}

    def evaluate(cands, level):
        cands = cands[:max(0, (a.budget - L.compiles) // max(1, len(versions)))]
        texts = {}
        for k, (rule, lay) in enumerate(cands):
            t = F.apply(lay)
            if t is not None:
                texts[f"l{level}-{k}"] = (rule, lay, t)
        res = L.build({n: t for n, (_, _, t) in texts.items()}) if texts else {}
        got = []
        for n, (rule, lay, t) in texts.items():
            sc, why = layout_score(res.get(n, {}), base)
            row = dict(level=level, rule=rule, layout=F.describe(lay), moves=len(lay), score=sc, why=why,
                       versions={v: dict(rows=res[n][v]["rows"], diff=res[n][v]["diff"]) for v in versions
                                 if v in res.get(n, {}) and "rows" in res[n][v]}, t=round(time.time() - t0, 1))
            log.write(json.dumps(row) + "\n")
            if sc is not None:
                got.append((sc, len(lay), rule, lay, t, row))
        log.flush()
        return got

    k = None
    if func:
        k = next((i for i, f in enumerate(F.funcs) if f.name == func), None)
        r = sorted(layout.reach(F))
        if k is not None:
            near = [F.funcs[g].name for g in r if g <= k][-3:]
            print(f"[{obj}] a definition can stand in front of {len(r)} of the {len(F.funcs)} functions; the last ones "
                  f"up to {func}: {', '.join(near) or 'none'}")
    first = layout.every(F, a.exhaustive, upto=k if a.target_only else None)
    exhaustive = first is not None
    if first is None:
        first = layout.layouts(F)
    for rule, lay in first:
        seen.add(F.counts(lay))
    print(f"[{obj}] round 1: {len(first)} layouts" + (" (every layout)" if exhaustive else ""))
    got = evaluate(first, 1)
    rows += got
    print(f"[{obj}] round 1 best {min([g[0] for g in got], default=None)} ({time.time() - t0:.0f} s, {L.compiles} compiles)")
    frontier, depth, done = got, 2, set()
    while not exhaustive and depth <= a.depth and L.compiles < a.budget and not any(g[0] == 0 for g in rows):
        beam = []
        for g in sorted(frontier, key=lambda g: (g[0], g[1])):
            key = F.counts(g[3])
            if key in done:
                continue
            done.add(key)
            beam.append(g)
            if len(beam) >= a.beam:
                break
        if not beam:
            break
        nxt = []
        for g in beam:
            nxt += layout.extend(F, g[3], seen)
        got = evaluate(nxt, depth)
        rows += got
        print(f"[{obj}] depth {depth}: {len(nxt)} layouts, best {min([g[0] for g in got], default=None)} "
              f"({time.time() - t0:.0f} s, {L.compiles} compiles)")
        frontier, depth = got, depth + 1
    log.close()
    shutil.rmtree(L.tmp, ignore_errors=True)
    for old in list(out.glob("zero-*.c")) + list(out.glob("zero-*.diff")) + [out / "best.c", out / "best.diff"]:
        if old.exists():
            old.unlink()
    rows.sort(key=lambda g: (g[0], g[1], g[2] != "data-place.reader"))
    zeros = [g for g in rows if g[0] == 0][:20]
    for k, (sc, n, rule, lay, t, row) in enumerate(zeros, 1):
        (out / f"zero-{k:02d}.c").write_text(t, encoding="latin-1")
        (out / f"zero-{k:02d}.diff").write_text(f"# {rule}: {row['layout']}\n" + fdiff(text, t))
    best = rows[0] if rows and rows[0][0] < base_total else None
    if best:
        (out / "best.c").write_text(best[4], encoding="latin-1")
        (out / "best.diff").write_text(f"# {best[2]}: {best[5]['layout']}\n" + fdiff(text, best[4]))
        show({v: dict(rows=best[5]["versions"][v]["rows"], diff=best[5]["versions"][v]["diff"]) for v in versions},
             f"best ({best[2]}: {best[5]['layout']})")
    summary = dict(object=obj, src=str(src), func=func, versions=versions, base=base_total,
                   base_diff={v: base[v]["diff"] for v in versions}, best=best[0] if best else base_total,
                   best_rule=best[2] if best else None, best_layout=best[5]["layout"] if best else None,
                   zeros=[dict(file=f"zero-{k:02d}", rule=g[2], layout=g[5]["layout"]) for k, g in enumerate(zeros, 1)],
                   layouts=len(rows), compiles=L.compiles, wall=round(time.time() - t0, 1))
    (out / "summary.json").write_text(json.dumps(summary, indent=1))
    print(f"[{obj}] start {base_total} -> best {summary['best']}; {len(zeros)} zero layouts; {L.compiles} compiles, "
          f"{time.time() - t0:.0f} s; results in {out}")
    if zeros:
        print(f"[{obj}] a zero is a candidate: read {out}/zero-01.diff, write the comments by hand, and gate it "
              "(tools/idiom/README.md, \"The file-level rule\")")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    r.add_argument("target")
    r.add_argument("--out")
    r.add_argument("-j", "--jobs", type=int, default=8)
    r.add_argument("--budget", type=int, default=2500, help="most compiles for the function")
    r.add_argument("--pair-k", type=int, default=24)
    r.add_argument("--beam", type=int, default=3)
    r.add_argument("--depth", type=int, default=3)
    r.add_argument("--all-rules", action="store_true", help="also the rules that are off by default")
    r.add_argument("--rules", help="only these rule ids or families, comma-separated")
    r.add_argument("--targeted-only", action="store_true", help="only rules whose symptoms the base diff shows")
    r.add_argument("--precedents-only", action="store_true", help="only the rules that matched the closest precedents (index.py)")
    r.add_argument("--no-precedents", action="store_true", help="do not look the residue up in the precedent index")
    s = sub.add_parser("sites")
    s.add_argument("target")
    s.add_argument("--show")
    s.add_argument("--all-rules", action="store_true")
    sub.add_parser("rules")
    t = sub.add_parser("target")
    t.add_argument("object")
    t.add_argument("func")
    t.add_argument("src")
    t.add_argument("--version", default="debug", choices=("us", "eu", "debug"))
    d = sub.add_parser("asmdiff")
    d.add_argument("target")
    d.add_argument("form", nargs="?")
    lo = sub.add_parser("layout")
    lo.add_argument("target", help="a target of `idiom.py target` (FUNC or its directory), or OBJECT when SRC.c follows")
    lo.add_argument("src", nargs="?", help="the C file to start from (every version's arms)")
    lo.add_argument("--func", help="the function to report on (the target's function by default)")
    lo.add_argument("--versions", default="us,eu,debug", help="comma-separated; each needs the main tree's build")
    lo.add_argument("-j", "--jobs", type=int, default=4)
    lo.add_argument("--budget", type=int, default=6000, help="most compiles (one per layout and version)")
    lo.add_argument("--exhaustive", type=int, default=2000,
                    help="build every layout when there are at most this many; else a first round and a beam")
    lo.add_argument("--target-only", action="store_true",
                    help="one layout per count vector up to --func (the layouts that can change it), not per whole file")
    lo.add_argument("--beam", type=int, default=3)
    lo.add_argument("--depth", type=int, default=3)
    lo.add_argument("--out")
    o = sub.add_parser("object")
    o.add_argument("workspace")
    o.add_argument("object")
    o.add_argument("--version", default="debug", choices=("us", "eu", "debug"))
    a = ap.parse_args()
    return {"run": cmd_run, "sites": cmd_sites, "rules": cmd_rules, "target": cmd_target, "asmdiff": cmd_asmdiff,
            "object": cmd_object, "layout": cmd_layout}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
