#!/usr/bin/env python3
"""worker.py - the container side of tools/idiom/idiom.py. Runs INSIDE the toolchain container.

    worker.py score TARGET_DIR VARIANT_DIR OUT.jsonl [-j N]
        compile every *.c of VARIANT_DIR with TARGET_DIR/compile.sh and score the object against
        TARGET_DIR/target.o. One JSON line per file:
        {"name", "score", "raw", "hash", "bd": {...}}   or   {"name", "score": null, "err"}
    worker.py rows TARGET_DIR FILE.c
        one JSON object: {"score", "raw", "target": [rows], "cand": [rows], "ops": [difflib opcodes]}
    worker.py objects JOBS.json OUT.jsonl [-j N]
        for `idiom.py layout`: run each job's compile command, compare every function of the object with the
        job's reference object (rows as idiom.split_functions gives them), and print a digest of the object's data.
        One JSON line per job: {"name", "version", "diff": {func: rows}, "rows", "funcs", "full": [funcs whose code
        with relocated immediates differs], "data"} or {"name", "version", "err"}. This command needs no
        decomp-permuter.

The scorer is decomp-permuter's (difflib algorithm, stack differences on), so `raw` is the score a permuter
run with --stack-diffs prints. decomp-permuter is not part of the repository: $CONKER_PERMUTER names a clone
(default tools/decomp-permuter, which .gitignore lists).

`score` is `raw` with the symbol of every %hi/%lo relocation masked. The target is the ROM's asm, which names
a folded address by itself (D_debug_800A6495) where a C object has symbol + offset (movement_obj+0x65): the
same bytes after the link, but the permuter's scorer counts each such row as a register difference, so `raw`
cannot reach 0 for a function that reads such an address. `score` is 0 exactly when nothing else differs.
A zero is a candidate, not a match: tools/MATCHING.md, "Idiom stage".
"""
import difflib
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ProcessPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
PERMUTER = os.environ.get("CONKER_PERMUTER") or os.path.join(os.path.dirname(HERE), "decomp-permuter")
sys.dont_write_bytecode = True
sys.path.insert(0, PERMUTER)

RE_RELOC = re.compile(r"%(hi|lo)\([^)]*\)")
RE_SP = re.compile(r"(-?(?:0x)?[0-9a-f]+)\(sp\)")
KW = dict(stack_differences=True, algorithm="difflib", debug_mode=False, ign_branch_targets=False, objdump_command=None)


def scorer_classes():
    """(Scorer, MaskScorer): the permuter's scorer, and the same with the symbol of every %hi/%lo relocation masked.
    Imported here, not at the top: `objects` and the tests need no decomp-permuter."""
    try:
        from src.scorer import Scorer
    except ImportError:
        sys.exit(f"decomp-permuter not found at {PERMUTER}: clone it there or set CONKER_PERMUTER (tools/idiom/README.md)")

    class MaskScorer(Scorer):
        def _objdump(self, o_file):
            _, lines = super()._objdump(o_file)
            for line in lines:
                if "%" in line.row:
                    line.row = RE_RELOC.sub(lambda m: f"%{m.group(1)}(SYM)", line.row)
            return "\n".join(line.row for line in lines), lines

    return Scorer, MaskScorer


_scorers = {}


def scorers(tdir):
    if tdir not in _scorers:
        t = os.path.join(tdir, "target.o")
        Scorer, MaskScorer = scorer_classes()
        _scorers[tdir] = (Scorer(t, **KW), MaskScorer(t, **KW))
    return _scorers[tdir]


def breakdown(tgt, cand):
    """Counts that name the residue class (the scorer returns only their weighted sum)."""
    sm = difflib.SequenceMatcher(None, [l.mnemonic for l in cand], [l.mnemonic for l in tgt], autojunk=False)
    bd = dict(stack=0, regalloc=0, branch=0, reorder=0, ins=0, dele=0, frame=0, likely=0, n=len(tgt))
    ins, dele = [], []
    for tag, i1, i2, j1, j2 in sm.get_opcodes():
        if tag == "equal":
            for k in range(i2 - i1):
                a, b = cand[i1 + k].row, tgt[j1 + k].row
                mn = cand[i1 + k].mnemonic
                if a == b:
                    continue
                if mn == "addiu" and "sp,sp," in a and "sp,sp," in b:
                    bd["frame"] += 1
                elif RE_SP.search(a) and RE_SP.search(b) and RE_SP.sub("X(sp)", a) == RE_SP.sub("X(sp)", b):
                    bd["stack"] += 1
                elif mn == "addiu" and ",sp," in a and a.rsplit(",", 1)[0] == b.rsplit(",", 1)[0]:
                    bd["stack"] += 1
                elif mn[0] in "bj" and a.split(",")[:-1] == b.split(",")[:-1]:
                    bd["branch"] += 1
                else:
                    bd["regalloc"] += 1
        else:
            ins += cand[i1:i2]
            dele += tgt[j1:j2]
    rest = [l.row for l in dele]
    common = 0
    for l in ins:
        if l.row in rest:
            rest.remove(l.row)
            common += 1
    bd["reorder"] = common
    bd["ins"] = len(ins) - common
    bd["dele"] = len(dele) - common
    likely = lambda ls: sum(1 for l in ls if l.mnemonic[0] == "b" and l.mnemonic.endswith("l") and l.mnemonic != "bal")  # noqa: E731
    bd["likely"] = abs(likely(ins) - likely(dele))
    return bd


def compile_one(tdir, path, o):
    p = subprocess.run([os.path.join(tdir, "compile.sh"), path, "-o", o], cwd=tdir,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    return None if p.returncode == 0 and os.path.exists(o) else p.stdout[-300:]


def score_one(args):
    tdir, path = args
    name = os.path.basename(path)
    with tempfile.TemporaryDirectory(dir="/dev/shm" if os.path.isdir("/dev/shm") else None) as td:
        o = os.path.join(td, "v.o")
        err = compile_one(tdir, path, o)
        if err is not None:
            return dict(name=name, score=None, err=err)
        try:
            plain, masked = scorers(tdir)
            raw, h = plain.score(o)
            score, _ = masked.score(o)
            _, cand = masked._objdump(o)
            bd = breakdown(masked.target_seq, cand)
        except Exception as e:  # noqa: BLE001
            return dict(name=name, score=None, err=repr(e)[:300])
        return dict(name=name, score=score, raw=raw, hash=h[:16], bd=bd)


def cmd_score(argv):
    tdir, vdir, out = [os.path.abspath(a) for a in argv[:3]]
    jobs = int(argv[argv.index("-j") + 1]) if "-j" in argv else 8
    files = sorted(os.path.join(vdir, f) for f in os.listdir(vdir) if f.endswith(".c"))
    with ProcessPoolExecutor(jobs) as ex, open(out, "w") as fo:
        for r in ex.map(score_one, [(tdir, f) for f in files], chunksize=2):
            fo.write(json.dumps(r) + "\n")
            fo.flush()


def cmd_rows(argv):
    tdir, path = os.path.abspath(argv[0]), os.path.abspath(argv[1])
    with tempfile.TemporaryDirectory() as td:
        o = os.path.join(td, "v.o")
        err = compile_one(tdir, path, o)
        if err is not None:
            sys.exit(err)
        plain, masked = scorers(tdir)
        raw, _ = plain.score(o)
        score, _ = masked.score(o)
        _, cand = masked._objdump(o)
    tgt = masked.target_seq
    sm = difflib.SequenceMatcher(None, [l.mnemonic for l in tgt], [l.mnemonic for l in cand], autojunk=False)
    print(json.dumps(dict(score=score, raw=raw, target=[l.row for l in tgt], cand=[l.row for l in cand],
                          ops=sm.get_opcodes())))


# ----------------------------------------------------------------------------- objects (idiom.py layout)
DATA_SECTIONS = (".data", ".rodata", ".bss", ".sdata", ".sbss")
OBJDUMP = "mips-linux-gnu-objdump"
_refs = {}


def objdump(args, o):
    """objdump's output for o, run in o's directory: the output names the file, and only its base name."""
    return subprocess.run([OBJDUMP] + args + [os.path.basename(o)], cwd=os.path.dirname(os.path.abspath(o)),
                          stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, errors="replace").stdout


def functions(o, mask=True):
    sys.path.insert(0, HERE)
    from idiom import split_functions
    return split_functions(objdump(["-dr", "--no-show-raw-insn", "-j", ".text"], o), mask)


def data_digest(o):
    """A digest of the object's data and function order: each data symbol with its section, offset and size, the
    order of the .text functions, the sizes of the data sections, and their bytes and relocations. objdump prints
    the file's base name: give each object the same name.

    IDO writes no ELF symbol for a static, file-scope or in a function. So two statics with the same bytes can trade
    places and keep the digest. layout.py does not move a definition across a function with an initialized static,
    or across an #if block with a definition in any arm, and `full` (below) compares the code with its relocated
    immediates, which name each static's offset."""
    secs = [x for s in DATA_SECTIONS for x in ("-j", s)]
    syms = sorted(" ".join(l.split()) for l in objdump(["-t"], o).splitlines()
                  if re.search(r"\s(%s|\*COM\*)\s" % "|".join(re.escape(s) for s in DATA_SECTIONS), l))
    heads = [" ".join(l.split()[1:3]) for l in objdump(["-h"], o).splitlines()
             if len(l.split()) > 2 and l.split()[1] in DATA_SECTIONS]
    funcs = [l.split() for l in objdump(["-t"], o).splitlines() if re.search(r"\sF\s+\.text\s", l)]
    order = ["text: " + " ".join(w[-1] for w in sorted(funcs, key=lambda w: int(w[0], 16)))]
    text = "\n".join(syms + heads + order) + "\n" + objdump(["-s"] + secs, o) + objdump(["-r"] + secs, o)
    return hashlib.sha1(text.encode()).hexdigest()


def rows_differ(a, b):
    return sum(max(i2 - i1, j2 - j1) for t, i1, i2, j1, j2 in
               difflib.SequenceMatcher(None, a, b, autojunk=False).get_opcodes() if t != "equal")


def object_one(job):
    """One job: compile, then compare with the reference. The object is deleted first, so a failed compile can not
    leave an old object to be scored; the command's own status decides (no pipe)."""
    o = os.path.join(job["dir"], job["obj"])
    if os.path.exists(o):
        os.unlink(o)
    p = subprocess.run(job["cmd"], shell=True, cwd=job["dir"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       text=True, errors="replace")
    if p.returncode != 0 or not os.path.exists(o):
        msg = "\n".join(l for l in p.stdout.splitlines() if "warning" not in l.lower())
        return dict(name=job["name"], version=job["version"], err=(msg or f"exit status {p.returncode}")[-600:])
    try:
        if job["ref"] not in _refs:
            _refs[job["ref"]] = (functions(job["ref"]), functions(job["ref"], mask=False))
        (ref, ref_full), mine = _refs[job["ref"]], functions(o)
        diff = {f: rows_differ(mine.get(f, []), rows) for f, rows in ref.items()}
        diff.update({f: len(rows) for f, rows in mine.items() if f not in ref})
        diff = {f: n for f, n in diff.items() if n}
        # the same code with relocated immediates and relocations: the functions whose addresses differ
        mine_full = functions(o, mask=False)
        full = sorted(f for f in set(ref_full) | set(mine_full) if ref_full.get(f) != mine_full.get(f))
        return dict(name=job["name"], version=job["version"], diff=diff, rows=sum(diff.values()), funcs=len(ref),
                    full=full, data=data_digest(o))
    finally:
        os.unlink(o)


def cmd_objects(argv):
    jobs_file, out = os.path.abspath(argv[0]), os.path.abspath(argv[1])
    n = int(argv[argv.index("-j") + 1]) if "-j" in argv else 4
    with open(jobs_file) as f:
        jobs = json.load(f)
    with ProcessPoolExecutor(n) as ex, open(out, "w") as fo:
        for r in ex.map(object_one, jobs, chunksize=1):
            fo.write(json.dumps(r) + "\n")
            fo.flush()


if __name__ == "__main__":
    {"score": cmd_score, "rows": cmd_rows, "objects": cmd_objects}[sys.argv[1]](sys.argv[2:])
