#!/usr/bin/env python3
"""Find reads of uninitialized memory on the replay path: Valgrind's memcheck runs the game program.

    port/tools/uninitscan.py [--cc gcc|clang] [--recording ORC] [--rom ROM] [--frames] [--jobs N]

Run it on the host, from the repository. It needs podman, the ROM and an attract recording
(`port/oracle/record.sh attract --frames 2400` writes build/oracle/attract.orc). The steps:

1. It builds the image of port/toolchain/valgrind/Containerfile: the port's toolchain image plus a pinned
   Valgrind. Only this step needs the network, once for each version of the two Containerfiles.
2. It builds the game program in port/build/uninit-CC: no sanitizers, -O0 -g, and linked statically. Memcheck
   needs the symbols of the 32-bit ld.so, and the snapshot has no debug package for the image's 32-bit C
   library. A static program has no ld.so. The cost is noise in the static C library, which the report leaves out.
3. It runs the program under memcheck, with the replay of the recording, up to the port's stop. PORT_DUMP is
   set, so the write of the dump reports undefined bytes that game code copied into memory.
4. It reports each distinct site: the kind of error, the function and line of the read, the call stack, and the
   stack allocation that made the value. A site is the read's function and line and the origin.
5. With --frames, it finds the first logic frame of each site. It runs the program again with
   PORT_ORACLE_FRAMES=N (the run stops after N STATE records) and bisects N, several runs at a time.

Memcheck reports an undefined value only where it chooses a branch, forms an address or goes to a system call.
A value that is only copied is reported only if it reaches the dump or the oracle output. Memcheck sees all game
RAM (the mapping at 0x80000000) as written, so stale bytes there are not found.
A read past an object is for the address sanitizer of the Debug builds. Valgrind is not linked into the port.

--opt O2 builds at -O2 -g and compares its sites with the -O0 report.
The report goes to port/build/uninitscan/CC-OPT/report.txt and to the standard output. Exit status: 0 if the run reached
the port's stop, 1 if not, 2 on a setup error.
"""
import argparse
import concurrent.futures
import hashlib
import os
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
PORT = REPO / "port"
OUT = PORT / "build" / "uninitscan"
VG_ARGS = ["valgrind", "--tool=memcheck", "--error-limit=no", "--track-origins=yes", "--num-callers=40", "-s",
           "--expensive-definedness-checks=yes",
           f"--fullpath-after={REPO}/"]
ERROR_KINDS = ("Conditional jump or move depends on uninitialised value",
               "Use of uninitialised value", "Syscall param")
STOP = re.compile(r"oracle: (\d+) STATE records, (\d+) equal VALUE reads; stopped: (.*)")
FRAME = re.compile(r"^==\d+==    (?:at|by) 0x[0-9A-F]+: (\S+) \((.+?)\)$")


def sh(cmd, **kw):
    return subprocess.run(cmd, check=True, **kw)


def image():
    base = "conker-port-tc:" + hashlib.sha256((PORT / "toolchain/Containerfile").read_bytes()).hexdigest()[:16]
    vgfile = PORT / "toolchain/valgrind/Containerfile"
    tag = "conker-port-vg:" + hashlib.sha256(base.encode() + vgfile.read_bytes()).hexdigest()[:16]
    if subprocess.run(["podman", "image", "exists", tag]).returncode != 0:
        if subprocess.run(["podman", "image", "exists", base]).returncode != 0:
            sh([str(PORT / "toolchain/run.sh"), "true"])  # builds the port's image
        print(f"uninitscan: building {tag} (needs the network once)", flush=True)
        sh(["podman", "build", "-q", "--build-arg", f"BASE=localhost/{base}", "-t", tag, "-f", str(vgfile),
            str(vgfile.parent)], stdout=subprocess.DEVNULL)
    return tag


def podman(tag, cmd, env=(), mounts=(), **kw):
    args = ["podman", "run", "--rm", "--network=none", "--userns=keep-id", "--security-opt", "label=disable",
            "--ulimit", "core=0",  # no vgcore files after the trap stub's abort
            "-v", f"{REPO}:{REPO}", "-w", str(REPO), "-e", "HOME=/tmp"]
    common = subprocess.run(["git", "-C", str(REPO), "rev-parse", "--path-format=absolute", "--git-common-dir"],
                            capture_output=True, text=True).stdout.strip()
    if common and not common.startswith(f"{REPO}/"):
        args += ["-v", f"{common}:{common}:ro"]
    for m in mounts:
        args += ["-v", f"{m}:{m}:ro"]
    for e in env:
        args += ["-e", e]
    return subprocess.run(args + [tag] + cmd, **kw)


def build(tag, cc, opt):
    bdir = PORT / "build" / (f"uninit-{cc}" if opt == "O0" else f"uninit-{cc}-{opt.lower()}")
    script = (f"cmake -S port -B {bdir} -G Ninja -DCMAKE_C_COMPILER={cc} -DCMAKE_BUILD_TYPE=None "
              f"'-DCMAKE_C_FLAGS=-{opt} -g' -DCMAKE_EXE_LINKER_FLAGS=-static >/dev/null && "
              f"cmake --build {bdir} --target conker >/dev/null")
    if podman(tag, ["bash", "-c", script]).returncode != 0:
        sys.exit("uninitscan: the build failed")
    return bdir / "conker"


def run(tag, prog, rom, rec, frames=None):
    """One memcheck run. Returns the stop line (or None) and the sites."""
    env = [f"PORT_ORACLE_REPLAY={rec}", f"PORT_ORACLE_OUT={OUT}/oracle-{frames or 'all'}.orc"]
    if frames:
        env.append(f"PORT_ORACLE_FRAMES={frames}")
    else:
        env.append(f"PORT_DUMP={OUT}/port.pdmp")
    r = podman(tag, VG_ARGS + [str(prog), str(rom)], env=env, mounts={rom.parent, rec.parent} - {REPO},
               capture_output=True, text=True, errors="replace")
    log = r.stdout + r.stderr
    (OUT / f"memcheck-{frames or 'all'}.log").write_text(log)
    stop = STOP.search(log)
    if "ERROR SUMMARY" not in log:
        stop = None
    return stop, parse(log)


def parse(log):
    """The sites of the -s summary: {key: site}. Errors whose read is in code with no line (the C library) are
    counted under the key None."""
    sites = {}
    summary = log[log.find("ERROR SUMMARY"):]  # -s lists each context after the first summary line
    for block in re.split(r"^==\d+== (?=\d+ errors? in context)", summary, flags=re.M)[1:]:
        lines = [ln for ln in block.splitlines() if not re.match(r"==\d+== Thread \d+:", ln)]
        m = re.match(r"(\d+) errors? in context", lines[0])
        kind = lines[1].split("== ", 1)[-1] if len(lines) > 1 else ""
        if not m or not kind.startswith(ERROR_KINDS):
            continue
        stack, origin, in_origin = [], None, False
        for ln in lines[2:]:
            if "was created by" in ln:
                in_origin = True
                continue
            f = FRAME.match(ln)
            if f:
                where = f.group(2)
                where = None if where.startswith("in ") else where.replace(f"{REPO}/", "")  # Clang: full paths
                if in_origin:
                    origin = origin or (f.group(1), where)
                else:
                    stack.append((f.group(1), where))
        if kind.startswith("Syscall param"):
            read = next((s for s in stack if s[1]), None)
        else:
            read = stack[0] if stack and stack[0][1] else None
        key = None if read is None else (kind, read, origin)
        site = sites.setdefault(key, {"count": 0, "stacks": []})
        site["count"] += int(m.group(1))
        if key is not None:
            site["stacks"].append(stack)
    return sites


WARN = re.compile(r"^(\S+?):(\d+):\d+: warning: (.*\[-W(?:maybe-|sometimes-)?uninitialized\])$")


def compile_warnings(bdir, cc):
    """Runs inside the container: compiles each game file of bdir's compile_commands.json with cc at -O2 and the
    uninitialized-use warnings, and prints each warning as FILE<TAB>LINE<TAB>MESSAGE."""
    import json
    import shlex
    flags = ["-O2", "-Wuninitialized", "-Wmaybe-uninitialized"] if cc == "gcc" else \
        ["-O2", "-Wuninitialized", "-Wsometimes-uninitialized"]
    jobs = []
    for e in json.loads((Path(bdir) / "compile_commands.json").read_text()):
        if not os.path.relpath(os.path.join(e["directory"], e["file"]), REPO).startswith("conker/"):
            continue
        args = shlex.split(e["command"])
        args = [cc] + [x for x in args[1:] if x not in ("-w", "-O0", "-g") and not x.startswith("-fsanitize")]
        args[args.index("-o") + 1] = "/dev/null"
        jobs.append((e["directory"], args + flags))

    def one(job):
        return subprocess.run(job[1], cwd=job[0], capture_output=True, text=True).stderr

    seen = set()
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as ex:
        for err in ex.map(one, jobs):
            for ln in err.splitlines():
                m = WARN.match(ln)
                if m:
                    path = os.path.relpath(os.path.realpath(m.group(1)), REPO)
                    seen.add((path, int(m.group(2)), m.group(3)))
    for w in sorted(seen):
        print("%s\t%d\t%s" % w)


def static_pass(tag, prog, rom, rec):
    """The warnings of GCC and Clang at -O2 on the game files, and the lines that the replay runs (callgrind). Returns
    the warnings on lines that ran and the count of all warnings."""
    warnings = []
    for cc in ("gcc", "clang"):
        bdir = PORT / "build" / f"uninit-{cc}-cc"
        cfg = (f"cmake -S port -B {bdir} -G Ninja -DCMAKE_C_COMPILER={cc} -DCMAKE_BUILD_TYPE=None "
               f"-DCMAKE_EXPORT_COMPILE_COMMANDS=ON >/dev/null && python3 port/tools/uninitscan.py "
               f"--compile-warnings {bdir} {cc}")
        r = podman(tag, ["bash", "-c", cfg], capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit(f"uninitscan: the compile of the game files with {cc} failed:\n{r.stderr[-2000:]}")
        warnings += [(cc,) + tuple(ln.split("\t")) for ln in r.stdout.splitlines() if ln.count("\t") == 2]
    cg = OUT / "callgrind.out"
    env = [f"PORT_ORACLE_REPLAY={rec}", f"PORT_ORACLE_OUT={OUT}/oracle-callgrind.orc"]
    podman(tag, ["valgrind", "--tool=callgrind", "--dump-line=yes", "--compress-strings=no", "--compress-pos=no",
                 f"--callgrind-out-file={cg}", str(prog), str(rom)], env=env,
           mounts={rom.parent, rec.parent} - {REPO}, capture_output=True)
    ran, fl = set(), None
    for ln in cg.read_text(errors="replace").splitlines():
        if ln.startswith(("fl=", "fi=", "fe=")):
            fl = ln[3:]
            fl = os.path.relpath(fl, REPO) if fl.startswith("/") else fl
        elif ln[:1].isdigit() and fl:
            ran.add((fl, int(ln.split()[0])))
    return [w for w in warnings if (w[1], int(w[2])) in ran], len(warnings)


def first_frames(tag, prog, rom, rec, keys, total, jobs):
    """The smallest N such that a run with PORT_ORACLE_FRAMES=N has the site, for each key."""
    lo = {k: 0 for k in keys}      # the site is absent at lo (0: no run)
    hi = {k: total for k in keys}  # and present at hi
    seen = {}
    while True:
        pending = [k for k in keys if hi[k] - lo[k] > 1]
        if not pending:
            break
        per = max(2, jobs // len(pending))
        points = set()
        for k in pending:
            step = max(1, -(-(hi[k] - lo[k]) // per))
            points.update(range(lo[k] + step, hi[k], step))
        points = sorted(p for p in points if p not in seen)
        if not points:
            break
        with concurrent.futures.ThreadPoolExecutor(jobs) as ex:
            for n, (stop, sites) in zip(points, ex.map(lambda n: run(tag, prog, rom, rec, n), points)):
                seen[n] = set(sites)
        for k in keys:
            for n in sorted(seen):
                if lo[k] < n < hi[k]:
                    if k in seen[n]:
                        hi[k] = n
                    else:
                        lo[k] = n
    return hi


def fmt(where):
    return where or "?"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--cc", default="gcc", choices=["gcc", "clang"])
    ap.add_argument("--recording", type=Path, default=REPO / "build/oracle/attract.orc")
    ap.add_argument("--rom", type=Path, default=REPO / "baserom.us.z64")
    ap.add_argument("--opt", default="O0", choices=["O0", "O2"],
                    help="the optimization of the build; O2 also compares its sites with the O0 report")
    ap.add_argument("--frames", action="store_true", help="find the first logic frame of each site")
    ap.add_argument("--jobs", type=int, default=min(8, os.cpu_count() or 1))
    ap.add_argument("--static", action="store_true",
                    help="also list the uninitialized-use warnings of GCC and Clang (-O2) on lines that the replay runs")
    ap.add_argument("--compile-warnings", nargs=2, metavar=("BUILD_DIR", "CC"), help=argparse.SUPPRESS)
    a = ap.parse_args()
    if a.compile_warnings:
        compile_warnings(*a.compile_warnings)
        return 0
    rom, rec = a.rom.resolve(), a.recording.resolve()
    for p in (rom, rec):
        if not p.is_file():
            print(f"uninitscan: {p} is missing (see the docstring)")
            return 2
    global OUT
    OUT = OUT / f"{a.cc}-{a.opt}"
    OUT.mkdir(parents=True, exist_ok=True)
    tag = image()
    prog = build(tag, a.cc, a.opt)
    stop, sites = run(tag, prog, rom, rec)
    if stop is None:
        print(f"uninitscan: the run did not reach the port's stop; see {OUT}/memcheck-all.log")
        return 1
    keys = sorted((k for k in sites if k is not None), key=lambda k: (k[1][1], k[0]))
    # The runs of the bisection set no PORT_DUMP, so a site of the dump's write has no frame.
    timed = [k for k in keys if not k[0].startswith("Syscall param")]
    first = first_frames(tag, prog, rom, rec, timed, int(stop.group(1)), a.jobs) if a.frames and timed else {}
    out = [f"uninitscan: {a.cc} -{a.opt}, {rec.name}: {stop.group(1)} STATE records, {stop.group(2)} equal VALUE reads, "
           f"stopped: {stop.group(3)}",
           f"{len(keys)} sites in game or port code; {sites.get(None, {'count': 0})['count']} errors in the "
           f"C library (static, not reported)", ""]
    for k in keys:
        kind, (fn, where), origin = k
        s = sites[k]
        line = f"{fn} ({where}): {kind}; {s['count']} errors"
        if k in first:
            line += f"; first in logic frame {first[k] - 1} (PORT_ORACLE_FRAMES={first[k]})"
        out.append(line)
        if origin:
            out.append(f"    value made by a stack allocation in {origin[0]} ({fmt(origin[1])})")
        for st in s["stacks"]:
            out.append("    stack: " + " < ".join(f"{f} ({fmt(w)})" for f, w in st if w)[:600])
        out.append("")
    places = sorted({f"{k[1][0]}\t{k[1][1]}" for k in keys})
    (OUT / "sites.txt").write_text("".join(p + "\n" for p in places))
    if a.opt != "O0":
        for base in sorted({f"{a.cc}-O0", "gcc-O0"}):
            f = OUT.parent / base / "sites.txt"
            if not f.is_file():
                out.append(f"No report of {base} to compare with (run --cc {base.split('-')[0]} --opt O0 first).")
                continue
            old = set(f.read_text().splitlines())
            out.append(f"Against {base}: {len(set(places) & old)} places in both; only at -{a.opt}: "
                       f"{sorted(set(places) - old) or 'none'}; only in {base}: {sorted(old - set(places)) or 'none'}")
        out.append("")
    if a.static:
        ran, total = static_pass(tag, prog, rom, rec)
        out.append(f"Static pass: {total} uninitialized-use warnings of GCC and Clang at -O2 in the game files; "
                   f"{len(ran)} on lines that the replay runs:")
        out += [f"    {cc}: {path}:{line}: {msg}" for cc, path, line, msg in sorted(ran, key=lambda w: (w[1], int(w[2])))]
    text = "\n".join(out)
    (OUT / "report.txt").write_text(text + "\n")
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
