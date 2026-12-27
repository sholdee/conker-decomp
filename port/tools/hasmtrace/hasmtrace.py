#!/usr/bin/env python3
"""Counts the calls of the hand-written routines in a reference run (port/docs/research/hasm-equiv.md).

    hasmtrace.py run ROM ROUTINES OUT [--frames 2400] [--emumode 1]     (in the conker-emu-hasmtrace image)
    hasmtrace.py report DIR                                              (on the host)

`run` boots ROM, the original US ROM (the matching build is byte-identical, so no build is needed and no code
moves), in the mupen64plus 2.6.0 core built with the debugger API. It puts an execution breakpoint on the entry
of each routine of ROUTINES (entries.py's routines.tsv). At each hit, the core stops before the routine's first
instruction runs; the callback reads ra and the frame number, counts the (entry, ra) pair and lets the core go
on. No game code changes. It writes OUT/hits.tsv: entry, ra, calls, first frame, last frame.

The debugger runs only in the interpreters: emulator mode 1 (cached interpreter, the default here) or 0. The
dyntrace and oracle runs use mode 2 (the dynamic recompiler). A frame is a rendered frame, counted by the
core's frame callback, as in tools/dyntrace/m64run.py.

`report` reads DIR/hits.tsv with entries.py's outputs in DIR and writes DIR/attract.tsv: one row per routine,
with its file, instruction counts, calls, first frame and callers. A caller is the function that holds ra - 8,
and the instruction there tells how the routine was entered: jal, jalr, or "fall" (no call instruction: a
fall-through or a branch from the routine before it, as math_cos runs into math_sin).
"""
import ctypes as C
import os
import sys
import time
from collections import defaultdict
from pathlib import Path


def run(rom, routines, out, frames, emumode):
    sys.path.insert(0, "/dyntrace")
    import m64run  # the dyntrace front end's Core class (project code); the core library is swapped below

    lib_path = "/opt/m64p/libmupen64plus-dbg.so.2"
    os.makedirs(out, exist_ok=True)
    cfg = os.path.join(out, ".m64cfg")
    os.makedirs(cfg, exist_ok=True)
    # m64run.Core loads libmupen64plus.so.2 from its directory: give it a directory with the debugger core
    m64dir = os.path.join(out, ".m64p")
    os.makedirs(m64dir, exist_ok=True)
    link = os.path.join(m64dir, "libmupen64plus.so.2")
    if not os.path.exists(link):
        os.symlink(lib_path, link)
    core = m64run.Core(m64dir, cfg)
    lib = core.lib
    core.set("Core", "R4300Emulator", emumode)
    core.set("Core", "OnScreenDisplay", False)
    core.set("Core", "DisableExtraMem", False)
    core.set("Core", "EnableDebugger", True)
    # the settings that make two runs equal (port/oracle/README.md, "Repeatability"): no random PI/SI interrupt
    # times, a fixed CPU core (emumode) and an empty save directory, so the EEPROM starts blank
    import tempfile
    save = tempfile.mkdtemp(prefix="hasmtrace-save-")
    core.set("Core", "RandomizeInterrupt", False)
    core.set("Core", "SaveSRAMPath", save)
    core.set("Core", "SaveStatePath", save)
    core.set("Video-General", "ScreenWidth", 320)
    core.set("Video-General", "ScreenHeight", 240)
    core.set("Video-General", "Fullscreen", False)

    entries = {}
    for line in open(routines).read().splitlines()[1:]:
        p = line.split("\t")
        entries[int(p[1], 16)] = p[0]

    data = open(rom, "rb").read()
    buf = C.create_string_buffer(data, len(data))
    rc = core.cmd(m64run.CMD_ROM_OPEN, len(data), buf)
    if rc:
        raise SystemExit("ROM_OPEN: " + m64run.err(rc))
    core.attach("/opt/m64p", "mupen64plus-video-rice.so", m64run.PLUGIN_GFX)
    # controller 1 plugged in (the keyboard, no key pressed) and 2-4 not, as in tools/dyntrace/m64run.py
    sec = "Input-SDL-Control1"
    for name, value in (("version", 2.0), ("mode", 0), ("device", -1), ("name", "Keyboard"), ("plugged", True),
                        ("plugin", 1), ("mouse", False)):
        core.set(sec, name, value)
    for i in (2, 3, 4):
        core.set("Input-SDL-Control%d" % i, "version", 2.0)
        core.set("Input-SDL-Control%d" % i, "plugged", False)
    core.attach("/opt/m64p", "mupen64plus-input-sdl.so", m64run.PLUGIN_INPUT)
    core.attach("/opt/m64p", "mupen64plus-rsp-hle.so", m64run.PLUGIN_RSP)

    class Bkp(C.Structure):
        _fields_ = [("address", C.c_uint32), ("endaddr", C.c_uint32), ("flags", C.c_uint)]

    hits = defaultdict(lambda: [0, 0, 0])  # (pc, ra) -> [calls, first frame, last frame]
    state = {"frame": 0, "regs": None}
    lib.DebugGetCPUDataPtr.restype = C.c_void_p
    RUNNING, CPU_REG_REG = 2, 2

    INITFUNC = C.CFUNCTYPE(None)
    UPDATEFUNC = C.CFUNCTYPE(None, C.c_uint)
    VIFUNC = C.CFUNCTYPE(None)

    @INITFUNC
    def on_init():
        lib.DebugSetRunState(RUNNING)
        for addr in entries:
            b = Bkp(addr, addr, 0x01 | 0x08)  # enabled, execute
            if lib.DebugBreakpointCommand(2, 0, C.byref(b)) < 0:
                raise SystemExit("breakpoint table full")

    @UPDATEFUNC
    def on_update(pc):
        if pc not in entries:  # a pause that is not one of our breakpoints: go on, count nothing
            lib.DebugSetRunState(RUNNING)
            lib.DebugStep()
            return
        regs = state["regs"]
        if regs is None:
            regs = state["regs"] = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(CPU_REG_REG))
        h = hits[(pc, regs[31] & 0xFFFFFFFF)]
        if not h[0]:
            h[1] = state["frame"]
        h[0] += 1
        h[2] = state["frame"]
        lib.DebugSetRunState(RUNNING)
        lib.DebugStep()

    @VIFUNC
    def on_vi():
        pass

    rc = lib.DebugSetCallbacks(on_init, on_update, on_vi)
    if rc:
        raise SystemExit("DebugSetCallbacks: " + m64run.err(rc))

    t0 = time.time()

    @m64run.FRAMEFUNC
    def on_frame(n):
        if state["frame"] == 0:
            off = C.c_int(0)
            core.cmd(m64run.CMD_CORE_STATE_SET, m64run.CORE_SPEED_LIMITER, C.byref(off))
        state["frame"] = n
        if n % 200 == 0:
            print("frame %d, %.0f s, %d calls" % (n, time.time() - t0, sum(h[0] for h in hits.values())),
                  flush=True)
        if n >= frames:
            core.cmd(m64run.CMD_STOP)

    core.cmd(m64run.CMD_SET_FRAME_CALLBACK, 0, C.cast(on_frame, C.c_void_p))
    rc = core.cmd(m64run.CMD_EXECUTE)
    with open(os.path.join(out, "hits.tsv"), "w") as f:
        f.write("entry\tname\tra\tcalls\tfirst_frame\tlast_frame\n")
        for (pc, ra), (n, first, last) in sorted(hits.items()):
            f.write("%08X\t%s\t%08X\t%d\t%d\t%d\n" % (pc, entries.get(pc, "?"), ra, n, first, last))
    print("hasmtrace: stopped at frame %d after %.1f s (EXECUTE: %s)" % (
        state["frame"], time.time() - t0, m64run.err(rc)))
    core.cmd(m64run.CMD_ROM_CLOSE)
    if state["frame"] < frames:
        sys.exit(3)


def report(d):
    d = Path(d)
    funcs = []
    for line in (d / "funcs.tsv").read_text().splitlines():
        a, s, n = line.split("\t")
        funcs.append((int(a, 16), int(s), n))
    funcs.sort()
    starts = [f[0] for f in funcs]
    import bisect

    def owner(addr):
        i = bisect.bisect_right(starts, addr) - 1
        if i < 0:
            return "?%08X" % addr
        # a hand-written glabel has no size: it reaches to the next symbol
        end = funcs[i][0] + funcs[i][1] if funcs[i][1] else (starts[i + 1] if i + 1 < len(starts) else addr + 1)
        if addr < end:
            return funcs[i][2]
        return "?%08X" % addr

    sites = {}
    for line in (d / "sites.tsv").read_text().splitlines():
        a, mn, ops, fn = line.split("\t")
        t = ops.split()[0] if mn == "jal" and ops else ""
        sites[int(a, 16)] = (mn, int(t, 16) if t else None)
    routines = {}
    rows = (d / "routines.tsv").read_text().splitlines()
    head = rows[0].split("\t")
    for line in rows[1:]:
        r = dict(zip(head, line.split("\t")))
        routines[int(r["address"], 16)] = r
    agg = defaultdict(lambda: {"calls": 0, "first": None, "last": 0, "callers": defaultdict(int)})
    for line in (d / "hits.tsv").read_text().splitlines()[1:]:
        pc, name, ra, n, first, last = line.split("\t")
        pc, ra, n, first, last = int(pc, 16), int(ra, 16), int(n), int(first), int(last)
        mn, target = sites.get(ra - 8, ("fall", None))
        # a jal to another entry: this routine was entered by a fall-through or a branch from that one
        how = "fall" if mn == "fall" or (mn == "jal" and target != pc) else mn
        g = agg[pc]
        g["calls"] += n
        g["first"] = first if g["first"] is None else min(g["first"], first)
        g["last"] = max(g["last"], last)
        g["callers"]["%s(%s)" % (owner(ra - 8) if how != "fall" else "-", how)] += n
    with open(d / "attract.tsv", "w") as f:
        f.write("name\taddress\tfile\tfile_instructions\tinstructions\tcalls\tfirst_frame\tlast_frame\tcallers\n")
        for pc, g in sorted(agg.items(), key=lambda kv: (kv[1]["first"], kv[0])):
            r = routines.get(pc, {})
            callers = sorted(g["callers"].items(), key=lambda kv: -kv[1])
            f.write("%s\t%08X\t%s\t%s\t%s\t%d\t%d\t%d\t%s\n" % (
                r.get("name", "?"), pc, r.get("file", "?"), r.get("file_instructions", "?"),
                r.get("instructions", "?"), g["calls"], g["first"], g["last"],
                " ".join("%s:%d" % kv for kv in callers)))
    print("%d routines ran" % len(agg))


if __name__ == "__main__":
    if sys.argv[1] == "run":
        args = sys.argv[2:]
        frames, emumode = 2400, 1
        if "--frames" in args:
            i = args.index("--frames"); frames = int(args[i + 1]); del args[i:i + 2]
        if "--emumode" in args:
            i = args.index("--emumode"); emumode = int(args[i + 1]); del args[i:i + 2]
        run(args[0], args[1], args[2], frames, emumode)
    elif sys.argv[1] == "report":
        report(sys.argv[2])
    else:
        raise SystemExit(__doc__)
