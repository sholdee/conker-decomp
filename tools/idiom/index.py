#!/usr/bin/env python3
"""index.py - the precedent index: which solved case does this function's residue look like?

A residue has a shape: the same instructions with every stack offset 4 higher, a branch-likely with a move
in its delay slot where the build has a plain branch and a nop, a register swap before a call. The index
turns the asm diff of a function's start form into signature tokens (the shape, no bytes and no rows), and
ranks the recorded cases by BM25 against them. For each close case it prints what happened there: the rules
of the idiom stage that matched it, or that only a device matched, or that the form broke another function,
and the folder that holds the notes.

    index.py lookup FUNC|DIR [-n 5]     the closest precedents for a target of idiom.py (builds its start form)
    index.py show FUNC|DIR              the signature tokens of a target's start form
    index.py add FUNC|DIR --outcome match|zero-alone|device|open [--rules a,b] [--note TEXT] [--where PATH ...]
                                        record a case in $CONKER_WS/idiom/precedents.jsonl (after the gate)
    index.py build --runs DIR --targets DIR [--labels TSV] [--out FILE]
                                        write an index from idiom.py run folders (how precedents.jsonl here was made)
    index.py eval                       leave-one-out: does the closest precedent name a rule of the case's own fix?

The index is two JSON-lines files: tools/idiom/precedents.jsonl (committed: the pilot's cases) and
$CONKER_WS/idiom/precedents.jsonl (yours, written by `add`; a case there replaces the committed one of the
same function). An entry holds signature tokens with counts, the outcome, rule ids, a short note and folder
names relative to $CONKER_WS. It holds no ROM bytes, no asm and no text from a notes file: the folders do.
check_entry() checks every field against a list of what it may be (the token forms, the rule ids, the symptom
names, the versions, folders under permuter-results/ or idiom/), and refuses a note with an instruction, a
register, an address or hex in it.
`idiom.py run` prints the closest precedents before it starts, and `--precedents-only` runs just their rules.

BM25 is computed here (Okapi, k1 1.5, b 0.75) over the token counts: no service and no package.
"""
import argparse
import collections
import json
import math
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import rules  # noqa: E402  (the rule ids and the symptom names; needs no build)

COMMITTED = HERE / "precedents.jsonl"
OUTCOMES = ("match", "zero-alone", "device", "open")
VERSIONS = ("us", "eu", "debug")

# Every token that signature() can give, and nothing else: an index entry is checked against this list, so a
# token cannot carry bytes, an address or a row.
CATS = "load|store|nop|move|arith|call|jump|branch|branch-likely|const|addiu|fp|other"
REGC = "v|a|t|s|f|zero|at|k0|k1|gp|sp|fp|ra"
TOKEN_RE = re.compile(
    r"^(?:frame:(?:differs|larger|smaller|[+-]\d{1,4})"
    r"|stack:(?:shift|[+-]\d{1,4})|stack@(?:%(c)s|addr)"
    r"|reg:(?:%(r)s)(?:>(?:%(r)s))?|reg:(?:before|after)-call|(?:reg|imm|row|reorder)@(?:%(c)s)"
    r"|(?:tgt|build)\+(?:%(c)s|reload|spill)|moved@(?:%(c)s|reload|spill)"
    r"|(?:tgt|build):likely-delay@(?:%(c)s)|tgt:latch(?:-likely)?"
    r"|only:(?:stack|registers|order)|same-length|size:(?:small|medium|large)"
    r"|src:(?:next-walk|switch|addr-of-local|label))$" % dict(c=CATS, r=REGC))
# What a note may not hold: it is one line of plain words about the outcome, written for the index.
NOTE_BAD = re.compile(
    r"0[xX][0-9a-fA-F]+|[0-9a-fA-F]*\d[0-9a-fA-F]{4,}|[0-9a-fA-F]{4,}\d[0-9a-fA-F]*"      # hex numbers, byte runs
    r"|\$\w+|%(?:hi|lo)\b|\(\s*(?:sp|a\d|v\d|t\d|s\d)\s*\)"                            # registers, relocations
    r"|\b(?:v[01]|a[0-3]|t[0-9]|s[0-7]|ra|sp|gp)\b"
    r"|\b(?:lui|jal|jalr|jr|addiu|addu|subu|lw|sw|lh|lhu|lb|lbu|sh|sb|lwc1|swc1|ldc1|sdc1|mtc1|mfc1|beq|bne|beqz|bnez"
    r"|beql|bnel|beqzl|bnezl|bgez|bltz|blez|bgtz|bc1[tf]l?|slti?u?|ori|andi|xori|sll|srl|sra|nop|mflo|mfhi|multu?)\b"
    r"|\b(?:func|D|jtbl|L)_\w*\d\w*")
PATH_RE = re.compile(r"^(?:permuter-results|idiom)(?:/[A-Za-z0-9_-]+)+$")   # a folder: no dots, so no file and no `..`

LOADS = {"lw", "lh", "lhu", "lb", "lbu", "lwc1", "ldc1", "lwl", "lwr"}
STORES = {"sw", "sh", "sb", "swc1", "sdc1", "swl", "swr"}
FP_PREFIX = ("add.", "sub.", "mul.", "div.", "c.", "cvt.", "mov.", "neg.", "abs.", "trunc.", "sqrt.", "mtc1", "mfc1", "bc1")
RE_SP = re.compile(r"(-?(?:0x)?[0-9a-f]+)\(sp\)")
RE_REG = re.compile(r"\$f\d+|\b(?:zero|at|v[01]|a[0-3]|t\d|s[0-8]|k[01]|gp|sp|fp|ra)\b")


# ----------------------------------------------------------------------------- signature
def category(mn):
    """A coarse class of a mnemonic."""
    if mn in LOADS:
        return "load"
    if mn in STORES:
        return "store"
    if mn == "nop":
        return "nop"
    if mn in ("move", "or", "addu") or mn == "mov.s":
        return "move" if mn == "move" else "arith"
    if mn in ("jal", "jalr"):
        return "call"
    if mn in ("jr", "j"):
        return "jump"
    if mn[0] == "b" and mn not in ("break",):
        return "branch-likely" if mn.endswith("l") and mn not in ("bal", "bgezal", "bltzal") else "branch"
    if mn in ("li", "lui", "addiu", "ori") or mn.startswith("li"):
        return "const" if mn != "addiu" else "addiu"
    if mn.startswith(FP_PREFIX):
        return "fp"
    if mn in ("slt", "sltu", "slti", "sltiu", "xori", "xor", "andi", "and", "sll", "srl", "sra", "subu", "mult", "multu", "div", "divu",
              "mflo", "mfhi", "nor", "negu", "sllv", "srlv", "srav"):
        return "arith"
    return "other"


def reg_class(r):
    if r.startswith("$f"):
        return "f"
    return r[0] if r[0] in "vats" and r not in ("sp", "at") else r


def split_row(row):
    mn, _, args = row.partition("\t")
    return mn.strip(), args.strip()


def to_int(s):
    return int(s, 16) if s.lower().startswith(("0x", "-0x")) else int(s)


def equal_row_tokens(a, b, k, tgt):
    """Tokens of two rows with the same mnemonic that differ (a: target, b: the build)."""
    mn, aa = split_row(a)
    _, ba = split_row(b)
    cat = category(mn)
    if mn == "addiu" and aa.startswith("sp,sp,") and ba.startswith("sp,sp,"):
        try:
            d = abs(to_int(aa.split(",")[2])) - abs(to_int(ba.split(",")[2]))
        except ValueError:
            return ["frame:differs"]
        return ["frame:differs", "frame:larger" if d > 0 else "frame:smaller", f"frame:{d:+d}"] if aa.split(",")[2].startswith("-") else []
    ma, mb = RE_SP.search(aa), RE_SP.search(ba)
    if ma and mb and RE_SP.sub("N(sp)", aa) == RE_SP.sub("N(sp)", ba):
        d = to_int(ma.group(1)) - to_int(mb.group(1))
        kind = "fp" if mn in ("swc1", "lwc1", "sdc1", "ldc1") else cat
        return ["stack:shift", f"stack:{d:+d}", f"stack@{kind}"]
    if mn == "addiu" and ",sp," in aa and aa.rsplit(",", 1)[0] == ba.rsplit(",", 1)[0]:
        try:
            d = to_int(aa.rsplit(",", 1)[1]) - to_int(ba.rsplit(",", 1)[1])
        except ValueError:
            return ["stack:shift"]
        return ["stack:shift", f"stack:{d:+d}", "stack@addr"]
    if cat in ("branch", "branch-likely", "jump") and aa.split(",")[:-1] == ba.split(",")[:-1]:
        return ["branch:target"]
    ra, rb = RE_REG.findall(aa), RE_REG.findall(ba)
    toks = []
    if ra != rb and len(ra) == len(rb):
        for x, y in zip(ra, rb):
            if x != y:
                cx, cy = reg_class(x), reg_class(y)
                toks.append(f"reg:{cx}" if cx == cy else f"reg:{cx}>{cy}")
        toks.append(f"reg@{cat}")
        if any(split_row(r)[0] in ("jal", "jalr") for r in tgt[k + 1:k + 4]):
            toks.append("reg:before-call")
        if any(split_row(r)[0] in ("jal", "jalr") for r in tgt[max(0, k - 3):k]):
            toks.append("reg:after-call")
    elif RE_REG.sub("R", aa) != RE_REG.sub("R", ba):
        toks.append(f"imm@{cat}")
    return toks or [f"row@{cat}"]


def block_tokens(T, C, i1, tgt):
    """Tokens of a run of rows that the target (T) and the build (C) do not share."""
    toks = []
    tc = collections.Counter(category(split_row(r)[0]) for r in T)
    cc = collections.Counter(category(split_row(r)[0]) for r in C)
    for cat in sorted(set(tc) | set(cc)):
        if tc[cat] > cc[cat]:
            toks += [f"tgt+{cat}"] * (tc[cat] - cc[cat])
        elif cc[cat] > tc[cat]:
            toks += [f"build+{cat}"] * (cc[cat] - tc[cat])
    common = collections.Counter(T) & collections.Counter(C)
    for row, n in common.items():
        toks += [f"reorder@{category(split_row(row)[0])}"] * n
    for rows, side in ((T, "tgt"), (C, "build")):
        for n, row in enumerate(rows):
            mn, args = split_row(row)
            cat = category(mn)
            if cat == "branch-likely":
                nxt = split_row(rows[n + 1])[0] if n + 1 < len(rows) else (split_row(tgt[i1 + n + 1])[0] if side == "tgt" and i1 + n + 1 < len(tgt) else "")
                if nxt:
                    toks.append(f"{side}:likely-delay@{category(nxt)}")
            if cat in ("branch", "branch-likely") and side == "tgt":
                try:
                    if int(args.split(",")[-1], 16) <= 4 * (i1 + n):
                        toks.append("tgt:latch-likely" if cat == "branch-likely" else "tgt:latch")
                except ValueError:
                    pass
            if RE_SP.search(args) and row not in common:
                if cat == "load":
                    toks.append(f"{side}+reload")
                elif cat == "store":
                    toks.append(f"{side}+spill")
    return toks


SRC_FEATURES = (            # the few source shapes that a diff does not show
    ("src:next-walk", r"(->|\.)\s*next\b"),
    ("src:switch", r"\bswitch\s*\("),
    ("src:addr-of-local", r"[(,]\s*&[a-z]\w*\s*[,)]"),
    ("src:label", r"^\s*[A-Za-z_]\w*:\s*;?\s*$"),
)


def signature(tgt, cand, ops, src=None):
    """{token: count} for the diff of a build (cand rows) against the target rows; ops are difflib opcodes
    (target, cand) on the mnemonics, as tools/idiom/worker.py `rows` gives them."""
    toks = []
    for tag, i1, i2, j1, j2 in ops:
        if tag == "equal":
            for k in range(i2 - i1):
                if tgt[i1 + k] != cand[j1 + k]:
                    toks += equal_row_tokens(tgt[i1 + k], cand[j1 + k], i1 + k, tgt)
        else:
            toks += block_tokens(tgt[i1:i2], cand[j1:j2], i1, tgt)
    c = collections.Counter(t for t in toks if t != "branch:target")  # a moved branch target only follows a size change
    for t in [t for t in c if t.startswith("tgt+")]:
        cat = t[4:]
        m = min(c[t], c.get("build+" + cat, 0))
        if m:  # the same kind of instruction on both sides: it moved, it is not extra
            c["moved@" + cat] += m
            c[t] -= m
            c["build+" + cat] -= m
    c = collections.Counter({t: n for t, n in c.items() if n > 0})
    n = len(tgt)
    kinds = {t.split(":")[0].split("@")[0].split("+")[0] for t in c}
    if kinds and kinds <= {"stack", "frame"}:
        c["only:stack"] += 1          # every instruction equal but the frame layout
    if kinds and kinds <= {"reg"}:
        c["only:registers"] += 1
    if kinds and kinds <= {"moved", "reorder"}:
        c["only:order"] += 1          # the same instructions in another order
    if len(tgt) == len(cand) and not any(t.startswith(("tgt+", "build+")) for t in c):
        c["same-length"] += 1
    c["size:small" if n < 60 else "size:medium" if n < 250 else "size:large"] += 1
    if src:
        for tok, pat in SRC_FEATURES:
            if re.search(pat, src, re.M):
                c[tok] += 1
    return dict(sorted(c.items()))


# ----------------------------------------------------------------------------- BM25
def bm25(query, docs, k1=1.5, b=0.75):
    """Scores of docs ([{token: count}]) for a query ({token: count}): Okapi BM25, query counts as weights
    (saturated the same way, so a token seen 40 times in the query does not drown the others)."""
    n = len(docs)
    if not n:
        return []
    df = collections.Counter(t for d in docs for t in d)
    avg = sum(sum(d.values()) for d in docs) / n or 1.0
    out = []
    for d in docs:
        dl = sum(d.values())
        s = 0.0
        for t, qf in query.items():
            f = d.get(t, 0)
            if not f:
                continue
            idf = math.log(1 + (n - df[t] + 0.5) / (df[t] + 0.5))
            s += idf * (f * (k1 + 1)) / (f + k1 * (1 - b + b * dl / avg)) * (qf * (k1 + 1)) / (qf + k1)
        out.append(s)
    return out


# ----------------------------------------------------------------------------- the index files
def check_entry(e):
    """Raise ValueError unless e is an index entry. An entry holds nothing but: tokens that signature() can give,
    an outcome, a version, symptom names, ids of existing rules, a note of plain words, and folders under
    $CONKER_WS/permuter-results or $CONKER_WS/idiom. Everything is checked against a list, not against a blacklist."""
    if not isinstance(e, dict) or not isinstance(e.get("function"), str) or not re.match(r"^[A-Za-z_]\w{0,63}$", e["function"]):
        raise ValueError(f"entry without a function name: {str(e)[:80]}")
    f = e["function"]
    extra = set(e) - {"function", "version", "outcome", "tokens", "rules", "note", "where", "symptoms"}
    if extra:
        raise ValueError(f"{f}: unknown keys {sorted(extra)}")
    if e.get("outcome") not in OUTCOMES:
        raise ValueError(f"{f}: outcome must be one of {OUTCOMES}")
    if e.get("version", "debug") not in VERSIONS:
        raise ValueError(f"{f}: version must be one of {VERSIONS}")
    toks = e.get("tokens")
    if not isinstance(toks, dict) or not toks:
        raise ValueError(f"{f}: no tokens")
    for t, n in toks.items():
        if not isinstance(t, str) or not TOKEN_RE.match(t) or type(n) is not int or not 1 <= n <= 100000:
            raise ValueError(f"{f}: {t!r} is not a signature token with a count")
    sym = e.get("symptoms", [])
    if not isinstance(sym, list) or not all(x in rules.SYMPTOMS for x in sym):
        raise ValueError(f"{f}: symptoms are names of {rules.SYMPTOMS}")
    rs = e.get("rules", [])
    known = set(rules.all_rules())
    if not isinstance(rs, list) or not all(isinstance(r, str) and r in known for r in rs):
        raise ValueError(f"{f}: rules are ids of tools/idiom rules: {rs!r}")
    where = e.get("where", [])
    if not isinstance(where, list) or not all(isinstance(w, str) and PATH_RE.match(w) for w in where):
        raise ValueError(f"{f}: `where` names folders under permuter-results/ or idiom/, relative to $CONKER_WS: {where!r}")
    note = e.get("note", "")
    if not isinstance(note, str) or len(note) > 160 or not re.match(r"^[ -~]*$", note):
        raise ValueError(f"{f}: the note is one short line of plain text")
    bad = NOTE_BAD.search(note)
    if bad:
        raise ValueError(f"{f}: the note holds {bad.group(0)!r}: no instructions, registers, addresses or hex in a note")
    return e


def read_index(path):
    out = []
    if path and Path(path).exists():
        for line in Path(path).read_text().splitlines():
            if line.strip():
                out.append(check_entry(json.loads(line)))
    return out


def load_index(local=None):
    """The committed entries with the local ones on top (a local entry replaces the committed one)."""
    by = collections.OrderedDict((e["function"], e) for e in read_index(COMMITTED))
    for e in read_index(local):
        by[e["function"]] = e
    return list(by.values())


def write_index(path, entries):
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    Path(path).write_text("".join(json.dumps(check_entry(e), sort_keys=True) + "\n" for e in sorted(entries, key=lambda e: e["function"])))


def closest(tokens, entries, n=5, skip=None):
    """[(score, entry)] of the n best entries for a signature; `skip` leaves one function out."""
    es = [e for e in entries if e["function"] != skip]
    scored = sorted(zip(bm25(tokens, [e["tokens"] for e in es]), range(len(es))), key=lambda x: (-x[0], x[1]))
    return [(s, es[i]) for s, i in scored[:n] if s > 0]


def describe(e):
    what = {"match": "matched with natural C", "zero-alone": "zero for the function alone, NOT a match",
            "device": "only a device matched", "open": "not solved"}[e["outcome"]]
    rules = (": " + " + ".join(e["rules"])) if e.get("rules") else ""
    note = f" ({e['note']})" if e.get("note") else ""
    return f"{what}{rules}{note}"


def precedent_rules(hits):
    """The rule ids of the close cases that a rule matched, best first: each rule scores the sum of its cases' scores."""
    score = collections.Counter()
    for s, e in hits:
        if e["outcome"] == "match":
            for r in e.get("rules", []):
                score[r] += s
    return [r for r, _ in sorted(score.items(), key=lambda x: (-x[1], x[0]))]


def print_hits(func, hits, out=sys.stdout):
    if not hits:
        print(f"[{func}] no precedent shares a signature token", file=out)
        return
    print(f"[{func}] closest precedents (BM25 on the diff's signature):", file=out)
    for s, e in hits:
        print(f"  {s:5.1f}  {e['function']}: {describe(e)}", file=out)
        for w in e.get("where", [])[:2]:
            print(f"         $CONKER_WS/{w}", file=out)


# ----------------------------------------------------------------------------- commands (need the container)
def target_signature(tdir, func, form=None):
    """(tokens, score) of a target's start form (or of another form of the function)."""
    import idiom
    prefix, base = idiom.load_target(tdir, func)
    text = form if form is not None else base
    out = idiom.idiom_ws() / "runs" / func
    out.mkdir(parents=True, exist_ok=True)
    f = out / "_signature.c"
    f.write_text(prefix + text + "\n", encoding="latin-1")
    o = idiom.crun(f"{idiom.permuter_env()}python3 {HERE}/worker.py rows {tdir} {f}", out)
    f.unlink()
    try:
        r = json.loads(o[o.index("{"):])
    except ValueError:
        sys.exit(o[-2000:])
    return signature(r["target"], r["cand"], r["ops"], text), r["score"]


def local_index():
    import idiom
    return idiom.idiom_ws() / "precedents.jsonl"


def cmd_lookup(a):
    import idiom
    tdir, func = idiom.target_dir(a.target)
    toks, score = target_signature(tdir, func)
    print(f"[{func}] start form scores {score}; signature: " + " ".join(f"{t}x{n}" if n > 1 else t for t, n in toks.items()))
    print_hits(func, closest(toks, load_index(local_index()), a.n, skip=func))


def cmd_show(a):
    import idiom
    tdir, func = idiom.target_dir(a.target)
    toks, score = target_signature(tdir, func)
    print(json.dumps(dict(function=func, score=score, tokens=toks), indent=1))


def cmd_add(a):
    import idiom
    tdir, func = idiom.target_dir(a.target)
    toks, _ = target_signature(tdir, func)
    e = dict(function=func, version=a.version, outcome=a.outcome, tokens=toks, rules=[r for r in (a.rules or "").split(",") if r],
             note=a.note or "", where=a.where or [f"idiom/runs/{func}"])
    path = local_index()
    entries = [x for x in read_index(path) if x["function"] != func] + [check_entry(e)]
    write_index(path, entries)
    print(f"{path}: {func} recorded ({describe(e)})")


def cmd_build(a):
    """An index from run folders of idiom.py: the start form's signature, and the run's own zero chain as the rules.
    --labels: a TSV `function<TAB>outcome<TAB>rules or -<TAB>note<TAB>folder ...` that overrides what the run says
    (a zero is not a match until it passed the gate, and only a person knows that)."""
    labels = {}
    if a.labels:
        for line in Path(a.labels).read_text().splitlines():
            if line.strip() and not line.startswith("#"):
                f = line.split("\t")
                labels[f[0]] = f[1:]
    versions = dict(x.split("=", 1) for x in a.version_of or [])
    entries = []
    for sj in sorted(Path(a.runs).glob("*/summary.json")):
        s = json.loads(sj.read_text())
        func = s["func"]
        tdir = Path(a.targets) / func
        if not (tdir / "base.c").exists():
            continue
        toks, _ = target_signature(tdir.resolve(), func)
        rules, outcome, note, where = [], "open", "", []
        if s["best"] == 0:
            for c in s["best_chain"]:
                rules += [r for r in c.split("@")[0].split("+") if r not in rules]
            outcome = "zero-alone"
        if func in labels:
            lab = labels[func] + [""] * 4
            outcome = lab[0] or outcome
            if lab[1]:
                rules = [] if lab[1] == "-" else lab[1].split(",")
            note = lab[2]
            where = [w for w in lab[3:] if w]
        entries.append(dict(function=func, version=versions.get(func, a.version), outcome=outcome, tokens=toks, rules=rules,
                            note=note, where=where, symptoms=s.get("symptoms", [])))
        print(f"{func}: {outcome} {rules}")
    write_index(a.out, entries)
    print(f"{a.out}: {len(entries)} cases")


def cmd_eval(a):
    """Leave-one-out over the cases a rule matched: do the closest precedents name a rule of the case's own fix?"""
    entries = load_index(None if a.committed else local_index())
    solved = [e for e in entries if e["outcome"] == "match" and e.get("rules")]
    fam = lambda rs: {r.split(".")[0] for r in rs}  # noqa: E731
    shared = sum(1 for e in solved if any(set(e["rules"]) & set(o["rules"]) for o in solved if o is not e))
    hit1 = hit8 = fam8 = 0
    for e in solved:
        hits = closest(e["tokens"], entries, 8, skip=e["function"])
        r1, r8 = precedent_rules(hits[:1]), precedent_rules(hits)[:5]
        ok1, ok8, okf = bool(set(r1) & set(e["rules"])), bool(set(r8) & set(e["rules"])), bool(fam(r8) & fam(e["rules"]))
        hit1, hit8, fam8 = hit1 + ok1, hit8 + ok8, fam8 + okf
        top = f"{hits[0][1]['function']} ({hits[0][1]['outcome']})" if hits else "-"
        print(f"  {'1' if ok1 else '5' if ok8 else 'f' if okf else '-'}  {e['function']:30s} {'+'.join(e['rules']):42s} closest: {top}")
    print(f"{len(solved)} cases that a rule matched ({shared} share a rule with another case, so only those can hit):")
    print(f"  the closest precedent names one of the case's rules: {hit1}")
    print(f"  one of the 5 best rules of the 8 closest precedents is one of the case's rules: {hit8}; is of the same family: {fam8}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("lookup")
    p.add_argument("target")
    p.add_argument("-n", type=int, default=5)
    p = sub.add_parser("show")
    p.add_argument("target")
    p = sub.add_parser("add")
    p.add_argument("target")
    p.add_argument("--outcome", required=True, choices=OUTCOMES)
    p.add_argument("--rules")
    p.add_argument("--note")
    p.add_argument("--where", nargs="*")
    p.add_argument("--version", default="debug", choices=VERSIONS)
    p = sub.add_parser("build")
    p.add_argument("--runs", required=True)
    p.add_argument("--targets", required=True)
    p.add_argument("--labels")
    p.add_argument("--out", default=str(COMMITTED))
    p.add_argument("--version", default="debug", choices=VERSIONS)
    p.add_argument("--version-of", nargs="*", metavar="FUNC=VERSION", help="the targets of another version")
    p = sub.add_parser("eval")
    p.add_argument("--committed", action="store_true", help="only tools/idiom/precedents.jsonl")
    a = ap.parse_args()
    return {"lookup": cmd_lookup, "show": cmd_show, "add": cmd_add, "build": cmd_build, "eval": cmd_eval}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
