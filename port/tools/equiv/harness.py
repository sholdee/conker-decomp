#!/usr/bin/env python3
"""The equivalence harness (ADR 0008; port/docs/research/hasm-equiv.md).

    harness.py RUNNER [SPEC...] [--cases FILE] [--count N] [--save FILE] [--jobs N] [--flush]

For each routine of the specs (port/tools/equiv/specs/<name>.py; default all), it makes the cases of the spec,
runs each one through the original routine in the interpreter (mips.py, the words of image.py) and through the
C version in RUNNER (port/tests/equiv_runner.c), and compares every output bit for bit: the return register,
each output region, the FCR31 flags against the host's MXCSR flags, and the trap outcome. It names the first
difference of each spec and prints one line per spec. It fails if a case differs, if the routine read
what the case does not give, or if an instruction of the routine's coverage list never ran.

--cases FILE runs the cases of a case file (one JSON case per line, the format that --save writes and that a
capture writes) instead of the generated ones. --count scales the random part of the generators. --jobs N runs the
specs at once in N forked processes (default one per CPU), each spec cut into chunks of cases; the output and the
--save file are the same for every N. --jobs 1 runs everything in one process.

By default both sides keep denormals, as the reference and the port do: the interpreter uses
the FPU's reference rule (fpu.py), and the runner clears the MXCSR's FTZ and DAZ. --flush checks the build option
PORT_FLUSH_DENORMALS instead: the VR4300's FS rule against the runner with FTZ and DAZ.
"""
import argparse
import importlib
import json
import multiprocessing
import os
import pickle
import queue
import random
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ProcessPoolExecutor
from concurrent.futures.process import BrokenProcessPool
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import fpu  # noqa: E402
import image as imagemod  # noqa: E402
import mips  # noqa: E402

STACK = 0x803F0000  # the routine's sp: below it is its frame, above it the caller's argument area
STACK_LOW = STACK - 0x10000
SENTINEL_REGS = ["s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "gp"]
SENTINEL_FREGS = range(20, 32)


class Region:
    """Bytes in N64 (big-endian) order at an N64 address (`addr`) or in a game global (`name`). layout gives the
    element sizes for the host's byte order: a list of (size, count), count None for the rest. `out`: the
    routine may write it and the harness compares it. `inp`: the case gives its bytes."""

    def __init__(self, data, addr=None, name=None, layout="w", out=False, inp=True, scratch=False):
        self.data, self.addr, self.name, self.out, self.inp = bytes(data), addr, name, out, inp
        self.layout, self.scratch = layout, scratch  # scratch: the routine may write it; nobody compares it

    def to_json(self):
        return {"data": self.data.hex(), "addr": self.addr, "name": self.name, "layout": self.layout,
                "out": self.out, "inp": self.inp, "scratch": self.scratch}

    @staticmethod
    def from_json(d):
        return Region(bytes.fromhex(d["data"]), d["addr"], d["name"], d["layout"], d["out"], d["inp"],
                      d.get("scratch", False))


class Case:
    def __init__(self, args, regions=(), fcr31=fpu.GAME_FCR31, note=""):
        self.args, self.regions, self.fcr31, self.note = list(args), list(regions), fcr31, note

    def to_json(self):
        return {"args": self.args, "regions": [r.to_json() for r in self.regions], "fcr31": self.fcr31,
                "note": self.note}

    @staticmethod
    def from_json(d):
        return Case(d["args"], [Region.from_json(r) for r in d["regions"]], d["fcr31"], d.get("note", ""))


class Spec:
    """A routine and its C version. args: o32 kinds of the arguments ("i" a 32-bit integer or pointer, "f" a
    float, "S<n>" a struct of n words by value). ret: "v", "i" (v0, 32 bits), "b" (v0, low 8 bits), "f" ($f0).
    cases(rnd, count): the generated cases. name identifies the spec in case files and expected.tsv. entry is
    the N64 routine (default name). cover: the routines whose every instruction must run (default the entry's
    own); unreachable: offsets in them that no path reaches. c_name: the runner's adapter (default entry).
    op: for a single FPU operation, the fpu.FPU method instead of a routine."""

    def __init__(self, name, args, ret, cases, cover=None, c_name=None, op=None, cover_end=None, unreachable=None,
                 setup=(), elf_only=False, known_missed=(), div0_reported=False, entry_regs=None, callees=(),
                 entry=None):
        self.name, self.args, self.ret, self.cases = name, args, ret, cases
        self.entry = entry or name
        # entry_regs: the value that the game has in a callee-saved register at the call, where the routine reads
        # it (in place of the sentinel); it must still come back unchanged. A register that is not callee-saved
        # (such as $t9, which gfx_clipCodePoint tests with no effect) is only set at the entry
        self.entry_regs = entry_regs or {}
        # callees: the C functions that the routine calls, run as their models in callees.py
        self.callees = list(callees)
        # div0_reported: a div by zero gives the reported VR4300 result (mips.py), not a trap. The harness counts
        # the cases that divide by zero, because their result rests on that report, not on the manual.
        self.div0_reported = div0_reported
        self.known_missed = set(known_missed)  # "routine+0xOFF" that the cases do not reach, for a stated reason
        self.setup = setup  # routines that the original runs first, with no arguments (their writes are free)
        self.elf_only = elf_only  # the routine reads data that only the ELF has (C data, not the .s files)
        self.unreachable = unreachable or {}  # routine -> byte offsets that no path reaches
        self.cover = cover if cover is not None else ([] if op else [self.entry])
        self.c_name, self.op, self.cover_end = c_name or self.entry, op, cover_end or {}


# The original side --------------------------------------------------------------------------------------------
def place_args(m, spec, args):
    """o32: the first two arguments go in $f12 and $f14 if they are floats and no integer came first; the
    others take the argument words in order, a0-a3 and then sp + 16."""
    slot, all_float = 0, True
    for kind, value in zip(spec.args, args):
        words = value if kind.startswith("S") else [value]
        if kind == "f" and all_float and slot < 2:
            m.setfreg(12 + 2 * slot, value)
            slot += 1
            continue
        all_float = False
        for w in words:
            if slot < 4:
                m.setreg(4 + slot, mips.sx32(w))
            else:
                m.mem.write(STACK + 4 * slot, 4, w)
            slot += 1


def prepare_image(img):
    if not hasattr(img, "bytes"):  # built once per image: the code words and the data, as bytes
        img.bytes = dict(img.data)
        for a, w in img.code.items():
            for i, v in enumerate(w.to_bytes(4, "big")):
                img.bytes[a + i] = v
        img.decoded = {}


FLUSH = False  # --flush; the worker processes fork with it


def run_original(img, spec, case):
    """Returns (outputs, error): outputs is a dict, error a SpecError text."""
    if spec.op:  # one FPU operation
        f = fpu.FPU(case.fcr31, reference=not FLUSH)
        out = {"trap": None, "ret": None}
        try:
            out["ret"] = getattr(f, spec.op)(*case.args) & 0xFFFFFFFF
        except fpu.Trap as t:
            out["trap"] = "%s (%s)" % (t.kind, t.reason)
        out["flags"] = (f.fcr31 >> 2) & 0x1F
        out["regions"] = []
        return out, None, set()
    prepare_image(img)
    m = mips.Machine(img.code, case.fcr31, img.bytes, img.decoded, reference=not FLUSH)
    m.div0_reported = spec.div0_reported
    m.symbol = img.symbol  # a callee's model can run an original routine (callees.collision_selectMap)
    if spec.callees:
        import callees as calleemod
        m.callees = {img.symbol(n): calleemod.MODELS[n] for n in spec.callees}
    m.setreg("sp", mips.sx32(STACK))
    m.setreg("ra", mips.sx32(mips.RETURN))
    for i, r in enumerate(SENTINEL_REGS):
        m.setreg(r, spec.entry_regs.get(r, 0x5E5E0000 + i))
    for k in SENTINEL_FREGS:
        m.setfreg(k, 0x40000000 + k)
    for r, v in spec.entry_regs.items():
        if r not in SENTINEL_REGS:
            m.setreg(r, v)
    regions = []
    for r in case.regions:
        addr = r.addr if r.addr is not None else img.symbol(r.name)
        if r.inp:
            m.mem.put(addr, r.data)
        regions.append((addr, r))
    out = {"trap": None, "ret": None, "regions": []}
    try:
        for name in spec.setup:
            m.call(img.symbol(name))
            m.setreg("ra", mips.sx32(mips.RETURN))
        place_args(m, spec, case.args)
        m.mem.written.clear()
        m.call(img.symbol(spec.entry))
    except fpu.Trap as t:
        out["trap"] = "%s (%s) at %08X" % (t.kind, t.reason, m.pc)
    except mips.SpecError as e:
        return None, "%s: %s" % (spec.name, e), m.seen
    out["flags"] = (m.fpu.fcr31 >> 2) & 0x1F
    out["div0"] = m.div0
    if out["trap"]:
        return out, None, m.seen
    if spec.ret in ("i", "b"):
        out["ret"] = m.r[2] & (0xFF if spec.ret == "b" else 0xFFFFFFFF)
    elif spec.ret == "f":
        out["ret"] = m.fg(0)
    for i, r in enumerate(SENTINEL_REGS):
        if m.r[mips.REG[r]] != spec.entry_regs.get(r, 0x5E5E0000 + i):
            return None, "%s: $%s is not restored" % (spec.name, r), m.seen
    for k in SENTINEL_FREGS:
        if m.f[k] != 0x40000000 + k:
            return None, "%s: $f%d is not restored" % (spec.name, k), m.seen
    if m.r[29] != mips.sx32(STACK):
        return None, "%s: sp is not restored" % spec.name, m.seen
    allowed = set()
    for addr, r in regions:
        if r.out or r.scratch:
            allowed.update(range(addr, addr + len(r.data)))
        if r.out:
            out["regions"].append(m.mem.get(addr, len(r.data)))
    stray = sorted(a for a in m.mem.written if a not in allowed and not STACK_LOW <= a < STACK + 0x100)
    if stray:
        return None, "%s: wrote %d bytes outside the output regions, first %08X" % (spec.name, len(stray),
                                                                                    stray[0]), m.seen
    return out, None, m.seen


# The C side ---------------------------------------------------------------------------------------------------
def layout_text(layout):
    return layout if isinstance(layout, str) else ",".join("%s%s" % (k, "*" if n is None else n) for k, n in layout)


def runner_line(spec, case):
    """name fcr31 nargs words... nregions [target layout out inp hex]..."""
    words = []
    for kind, v in zip(spec.args, case.args):
        words += v if kind.startswith("S") else [v]
    parts = [spec.c_name, "%08x" % case.fcr31, str(len(words))] + ["%08x" % (w & 0xFFFFFFFF) for w in words]
    # a scratch region that is a game global is the original's own working memory: the C has none
    regions = [r for r in case.regions if not (r.scratch and r.name)]
    parts.append(str(len(regions)))
    for r in regions:
        target = "@%08x" % r.addr if r.addr is not None else r.name
        parts += [target, layout_text(r.layout), str(int(r.out)), str(int(r.inp)), r.data.hex() or "-"]
    return " ".join(parts)


def run_c(runner, spec, cases):
    text = "".join(runner_line(spec, c) + "\n" for c in cases)
    p = subprocess.run([runner] + (["flush"] if FLUSH else []), input=text, capture_output=True, text=True)
    if p.returncode:
        raise SystemExit("%s failed (%d): %s" % (runner, p.returncode, p.stderr[-2000:]))
    outs = []
    for line in p.stdout.splitlines():
        f = line.split()
        outs.append({"ret": None if f[0] == "-" else int(f[0], 16), "mxcsr": int(f[1], 16),
                     "regions": [bytes.fromhex(x) if x != "-" else b"" for x in f[2:]]})
    if len(outs) != len(cases):
        raise SystemExit("%s gave %d results for %d cases" % (runner, len(outs), len(cases)))
    return outs


# Compare ------------------------------------------------------------------------------------------------------
MXCSR_TO_FLAGS = ((0, fpu.FLAG_V), (2, fpu.FLAG_Z), (3, fpu.FLAG_O), (4, fpu.FLAG_U), (5, fpu.FLAG_I))


def host_flags(mxcsr):
    return sum(flag for bit, flag in MXCSR_TO_FLAGS if mxcsr & (1 << bit)) >> 2


def flag_text(f):
    return "".join(n for bit, n in ((4, "V"), (3, "Z"), (2, "O"), (1, "U"), (0, "I")) if f & (1 << bit)) or "-"


def value_difference(spec, case, n64, host):
    """The first wrong return value or output byte, if any."""
    if spec.ret != "v" and n64["ret"] != host["ret"]:
        return "return: N64 %08X, C %08X" % (n64["ret"], host["ret"] or 0)
    outs = [r for r in case.regions if r.out]
    for r, a, b in zip(outs, n64["regions"], host["regions"]):
        if a != b:
            i = next(k for k in range(len(a)) if k >= len(b) or a[k] != b[k])
            where = r.name or "%08X" % r.addr
            return "%s + %d: N64 %s, C %s" % (where, i, a[i:i + 8].hex(), b[i:i + 8].hex())
    return None


def compare(spec, case, n64, host):
    """Map each difference class to its first detail. If the N64 returns, a wrong value and a host
    invalid flag count independently. Only report 'flags' when nothing else differs."""
    host_invalid = bool(host["mxcsr"] & 1)
    if n64["trap"]:
        operand = "operand" in n64["trap"] or "signaling NaN" in n64["trap"]
        if host_invalid and not operand and (n64["trap"].startswith("V") or "32-bit range" in n64["trap"]
                                             or "of an infinity" in n64["trap"]):
            return {}  # an invalid operation, or a conversion out of range: both raise invalid
        cls = "trap"
        if n64["trap"].startswith("Ov"):
            cls = "overflow"  # add, addi or sub: the C wraps
        elif operand:
            cls = "operand"  # a NaN operand, or with --flush a denormal one: the host (no trap on a quiet NaN, and with
            # --flush DAZ) goes on
        return {cls: "the N64 traps, %s; the host %s" % (
            n64["trap"], "raises invalid" if host_invalid else "raises no invalid flag and goes on")}
    diffs = {}
    value = value_difference(spec, case, n64, host)
    if value:
        diffs["value"] = value
    if host_invalid:
        diffs["trap"] = "the host raises invalid; the N64 does not trap"
    if diffs:
        return diffs
    hf = host_flags(host["mxcsr"])
    if n64["flags"] != hf:
        diffs["flags"] = "FCR31 flags %s, host flags %s" % (flag_text(n64["flags"]), flag_text(hf))
    return diffs


def coverage(img, spec, seen):
    """The instructions of spec.cover that never ran (nops excluded). A routine ends at the next code label that
    a jal or a symbol names, or at cover_end."""
    missed = []
    starts = sorted(img.entries)
    for name in spec.cover:
        a0 = img.symbol(name)
        end = spec.cover_end.get(name)
        if isinstance(end, tuple):  # (label, byte offset)
            end = img.symbol(end[0]) + end[1]
        end = end or next((a for a in starts if a > a0), max(img.code) + 4)
        missed += ["%s+0x%X" % (name, a - a0) for a in range(a0, end, 4)
                   if a in img.code and a not in seen and img.code[a] != 0
                   and a - a0 not in spec.unreachable.get(name, ())]
    return missed


def load_specs(names):
    """Load each named spec and every spec of a named file (specs/<name>.py). No names: every spec."""
    out = []
    spec_dir = HERE / "specs"
    sys.path.insert(0, str(spec_dir))
    for path in sorted(spec_dir.glob("*.py")):
        specs = importlib.import_module(path.stem).SPECS
        if names and path.stem not in names:
            specs = [spec for spec in specs if spec.name in names]
        out += specs
    return out


# The run ---------------------------------------------------------------------------------------------------------
CHUNK_CASES = 500  # a chunk ends after this many cases, or after CHUNK_BYTES bytes of regions
CHUNK_BYTES = 4 << 20


def chunks(cases):
    """Cuts a stream of cases into ordered chunks. A cut depends only on the cases, never on --jobs, so every --jobs
    runs the same chunks: the C side starts one runner for each chunk, and the runner keeps its memory from one
    case to the next."""
    chunk, size = [], 0
    for c in cases:
        chunk.append(c)
        size += sum(len(r.data) for r in c.regions)
        if len(chunk) >= CHUNK_CASES or size >= CHUNK_BYTES:
            yield chunk
            chunk, size = [], 0
    if chunk:
        yield chunk


def read_cases(path, name):
    """The cases of routine `name` in a case file, in file order. Only a line that holds the name is parsed."""
    key = json.dumps(name)
    with open(path) as f:
        for line in f:
            if key in line and line.strip():
                row = json.loads(line)
                if row["routine"] == name:
                    yield Case.from_json(row["case"])


def case_stream(spec, a):
    return read_cases(a.cases, spec.name) if a.cases else spec.cases(random.Random(spec.name), a.count)


def save_text(spec, cases):
    return "".join(json.dumps({"routine": spec.name, "case": c.to_json()}) + "\n" for c in cases)


def run_chunk(img, runner, spec, cases):
    """One chunk through the original and the C version, and the comparison. The result is a summary, small enough
    to send from a worker process: the cases stay in the worker."""
    rows = [run_original(img, spec, c) for c in cases]
    good = [(c, o) for c, (o, _, _) in zip(cases, rows) if o is not None]
    host = run_c(runner, spec, [c for c, _ in good]) if good else []
    diffs, first = {}, {}
    for (c, o), h in zip(good, host):
        for cls, detail in compare(spec, c, o, h).items():
            diffs[cls] = diffs.get(cls, 0) + 1
            first.setdefault(cls, (Case(c.args, (), c.fcr31, c.note), detail))
    seen = set()
    for _, _, s in rows:
        seen |= s
    return {"cases": len(cases), "errors": [e for _, e, _ in rows if e], "diffs": diffs, "first": first,
            "traps": sum(1 for o, _, _ in rows if o and o["trap"]),
            "div0": sum(1 for o, _, _ in rows if o and o.get("div0")), "seen": seen}


def merge(img, spec, parts, seen):
    """The result of a spec from the summaries of its chunks, in chunk order: the same as one pass over the cases."""
    r = {"cases": 0, "errors": [], "diffs": {}, "first": {}, "traps": 0, "div0": 0}
    for p in parts:
        r["cases"] += p["cases"]
        r["errors"] += p["errors"]
        r["traps"] += p["traps"]
        r["div0"] += p["div0"]
        for cls, n in p["diffs"].items():
            r["diffs"][cls] = r["diffs"].get(cls, 0) + n
        for cls, v in p["first"].items():
            r["first"].setdefault(cls, v)
        seen |= p.get("seen", set())
    r["missed"] = [m for m in coverage(img, spec, seen) if m not in spec.known_missed] if not r["errors"] else []
    return r


def run_spec(img, runner, spec, cases):
    """One spec in this process."""
    return merge(img, spec, [run_chunk(img, runner, spec, c) for c in chunks(cases)], set())


def run_serial(img, a, specs, report):
    """--jobs 1: each spec in turn, one chunk at a time, in this process."""
    for i, spec in enumerate(specs):
        if i in a.skip:
            report(spec, None)
            continue
        parts = []
        for cases in chunks(case_stream(spec, a)):
            if a.save:
                with open(a.save, "a") as f:
                    f.write(save_text(spec, cases))
            parts.append(run_chunk(img, a.runner, spec, cases))
        if parts or not a.cases:
            report(spec, merge(img, spec, parts, set()))


_CTX = None  # (img, args, specs, temporary directory) for the worker processes, which fork with it


def _generate(i):
    """A worker: makes the cases of spec i and writes each chunk to a file. Returns the number of chunks."""
    img, a, specs, tmp = _CTX
    n = 0
    for cases in chunks(case_stream(specs[i], a)):
        with open(os.path.join(tmp, "%d.%d.pickle" % (i, n)), "wb") as f:
            pickle.dump(cases, f, pickle.HIGHEST_PROTOCOL)
        n += 1
    return n


def _run(i, k):
    """A worker: runs chunk k of spec i, and writes its lines of the --save file."""
    img, a, specs, tmp = _CTX
    path = os.path.join(tmp, "%d.%d.pickle" % (i, k))
    with open(path, "rb") as f:
        cases = pickle.load(f)
    os.remove(path)
    if a.save:
        with open(os.path.join(tmp, "%d.%d.save" % (i, k)), "w") as f:
            f.write(save_text(specs[i], cases))
    return run_chunk(img, a.runner, specs[i], cases)


CHUNK_PREFIX = "equiv-"
OWNER = "owner"


def owner_text(pid):
    """The owner file of a chunk directory: the PID of the run, the start time of that process (field 22 of
    /proc/PID/stat) and its PID namespace. A later run uses them to tell a dead owner from a live one. With no
    /proc, only the PID, which no run removes (owner_dead)."""
    try:
        stat = Path("/proc/%d/stat" % pid).read_text()
        return "%d %s %s\n" % (pid, stat.rsplit(")", 1)[1].split()[19], os.readlink("/proc/self/ns/pid"))
    except OSError:
        return "%d\n" % pid


def owner_dead(text):
    """True only if the owner file names a process that surely no longer runs: in this PID namespace, its PID
    has no process, or a process that started at another time (a PID used again). Any doubt keeps it."""
    try:
        pid, start, ns = text.split()
        pid = int(pid)
        if ns != os.readlink("/proc/self/ns/pid"):
            return False
        stat = Path("/proc/%d/stat" % pid).read_text()
    except FileNotFoundError:
        return True
    except (OSError, ValueError):
        return False
    return stat.rsplit(")", 1)[1].split()[19] != start


def remove_stale_chunk_dirs(base):
    """Remove the chunk directories in base whose run's process no longer exists.
    A SIGKILL of a run skips its `finally`, and its chunks (gigabytes) would stay in the tmpfs /tmp. A
    directory with no readable owner file, another user's directory and a live run's directory stay."""
    if not os.path.isdir("/proc/self"):
        return
    for name in os.listdir(base):
        path = os.path.join(base, name)
        if not name.startswith(CHUNK_PREFIX) or os.path.islink(path) or not os.path.isdir(path):
            continue
        try:
            if os.stat(path).st_uid != os.getuid():
                continue
            with open(os.path.join(path, OWNER)) as f:
                text = f.read()
        except OSError:
            continue
        if owner_dead(text):
            shutil.rmtree(path, ignore_errors=True)


def chunk_dir(base=None):
    """A new chunk directory in base (default the temporary directory), with this process as its owner, after
    the stale directories of dead runs there are removed. It prints nothing."""
    base = base or tempfile.gettempdir()
    remove_stale_chunk_dirs(base)
    tmp = tempfile.mkdtemp(prefix=CHUNK_PREFIX, dir=base)
    with open(os.path.join(tmp, OWNER), "w") as f:
        f.write(owner_text(os.getpid()))
    return tmp


def run_parallel(img, a, specs, report):
    """Every spec at once, in `a.jobs` forked worker processes. A worker makes the cases of one spec and cuts them
    into chunks, which other workers run. This process reports the specs in order, each when its chunks are done, so
    the output and the --save file are the same as in run_serial. Only the chunks of cases that wait for a worker
    are on disk."""
    global _CTX
    prepare_image(img)  # before the fork, so the workers share it
    tmp = chunk_dir()
    _CTX = (img, a, specs, tmp)
    done = queue.SimpleQueue()
    state = [{"chunks": None, "parts": {}, "fail": {}, "seen": set()} for _ in specs]
    # not multiprocessing.Pool: its map waits forever for the chunk of a worker that dies
    pool = ProcessPoolExecutor(a.jobs, mp_context=multiprocessing.get_context("fork"))

    def submit(key, fn, *args):
        try:
            f = pool.submit(fn, *args)
        except BrokenProcessPool as e:
            state[key[0]]["fail"][key[1]] = e
            return
        f.key = key
        f.add_done_callback(done.put)

    def fail(spec, e):
        if isinstance(e, BrokenProcessPool):
            raise SystemExit("equiv: %s: a worker process died (%s)" % (spec.name, e))
        raise e

    try:
        for i in range(len(specs)):
            if i not in a.skip:
                submit((i, -1), _generate, i)
        nxt = 0
        while True:
            while nxt < len(specs):  # report each spec whose chunks are done, in order
                st, spec = state[nxt], specs[nxt]
                if nxt in a.skip:
                    report(spec, None)
                    nxt += 1
                    continue
                if -1 in st["fail"]:
                    fail(spec, st["fail"][-1])
                if st["chunks"] is None:
                    break
                for k in range(st["chunks"]):  # the first failure in chunk order, as in run_serial
                    if k not in st["parts"]:
                        if k in st["fail"]:
                            fail(spec, st["fail"][k])
                        break
                if len(st["parts"]) < st["chunks"]:
                    break
                parts = [st["parts"][k] for k in range(st["chunks"])]
                if a.save:
                    with open(a.save, "a") as out:
                        for k in range(st["chunks"]):
                            part = os.path.join(tmp, "%d.%d.save" % (nxt, k))
                            with open(part) as f:
                                shutil.copyfileobj(f, out)
                            os.remove(part)
                if parts or not a.cases:
                    report(spec, merge(img, spec, parts, st["seen"]))
                state[nxt] = None
                nxt += 1
            if nxt == len(specs):
                return
            f = done.get()
            (i, k), st = f.key, state[f.key[0]]
            e = f.exception()
            if e is not None:
                st["fail"][k] = e
            elif k < 0:
                st["chunks"] = f.result()
                for kk in range(st["chunks"]):
                    submit((i, kk), _run, i, kk)
            else:
                r = f.result()
                st["seen"] |= r.pop("seen")
                st["parts"][k] = r
    finally:
        pool.shutdown(wait=True, cancel_futures=True)
        _CTX = None
        shutil.rmtree(tmp, ignore_errors=True)


def read_expect(path, build, flush):
    """The rows of an --expect TSV that apply to this run: spec -> the classes it may show. A row's fourth column,
    if not empty, names the only C build (COMPILER-TYPE) that it applies to. Its fifth column, if not empty, names the
    only mode: `flush` (with --flush) or `default` (without). So a class that only one mode produces is not allowed
    in the other mode."""
    expect = {}
    for n, line in enumerate(Path(path).read_text().splitlines(), 1):
        if not line or line.startswith("#"):
            continue
        f = line.split("\t")
        mode = f[4] if len(f) > 4 else ""
        if mode not in ("", "flush", "default"):
            raise SystemExit("%s:%d: the mode column is %r, not empty, flush or default" % (path, n, mode))
        if len(f) > 3 and f[3] and f[3] != build:
            continue
        if mode and mode != ("flush" if flush else "default"):
            continue
        expect.setdefault(f[0], set()).update(f[1].split(","))
    return expect


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("runner")
    ap.add_argument("specs", nargs="*")
    ap.add_argument("--cases")
    ap.add_argument("--count", type=int, default=1)
    ap.add_argument("--save")
    ap.add_argument("--expect", help="a TSV of spec and expected difference classes; listed ones may differ")
    ap.add_argument("--build", default="", help="the C build (COMPILER-TYPE): an --expect row with a fourth column "
                    "applies only to that build")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 1,
                    help="worker processes (default: one per CPU); 1 runs everything in this process")
    ap.add_argument("--flush", action="store_true", help="the VR4300's FS rule and a runner with FTZ and DAZ (the "
                    "build option PORT_FLUSH_DENORMALS) instead of denormals kept on both sides")
    a = ap.parse_args(argv)
    global FLUSH
    FLUSH = a.flush
    img, source = imagemod.default_image()
    expect = read_expect(a.expect, a.build, a.flush) if a.expect else {}
    failed = False
    print("equiv: original words from %s" % ("the ELF " + str(imagemod.ELF) if source == "elf" else "the .s files"))
    sys.stdout.flush()

    def report(spec, r):
        nonlocal failed
        if r is None:
            print("%-28s SKIP  needs the matching build's ELF (its data is C data)" % spec.name)
            return
        allowed = expect.get(spec.name, set())
        bad = r["errors"] or (r["missed"] and not a.cases) or set(r["diffs"]) - allowed
        failed |= bool(bad)
        diff_text = ", ".join("%s %d" % kv for kv in sorted(r["diffs"].items())) or "none"
        print("%-28s %s  %5d cases, %d trap on the N64, %d errors; differences: %s%s" % (
            spec.name, "FAIL" if bad else ("KNOWN" if r["diffs"] else "PASS"), r["cases"], r["traps"],
            len(r["errors"]), diff_text, "" if not allowed else " (expected: %s)" % ",".join(sorted(allowed))))
        if spec.div0_reported:
            print("    %d cases divide by zero (the reported VR4300 result, not the manual's)" % r["div0"])
        for e in r["errors"][:3]:
            print("    error: %s" % e)
        if r["missed"] and not a.cases:
            print("    %d instructions never ran: %s" % (len(r["missed"]), " ".join(r["missed"][:12])))
        for cls, (c, text) in sorted(r["first"].items()):
            print("    first %s difference: %s" % (cls, text))
            print("      case: args %s%s%s" % (" ".join(
                "%08x" % x if isinstance(x, int) else str(x) for x in c.args),
                " fcr31 %08x" % c.fcr31 if c.fcr31 != fpu.GAME_FCR31 else "", " (%s)" % c.note if c.note else ""))
        sys.stdout.flush()

    specs = load_specs(a.specs)
    a.skip = {i for i, spec in enumerate(specs) if spec.elf_only and source != "elf"}  # these need the ELF
    (run_serial if a.jobs <= 1 else run_parallel)(img, a, specs, report)
    print("equiv: %s" % ("FAIL" if failed else "PASS"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
