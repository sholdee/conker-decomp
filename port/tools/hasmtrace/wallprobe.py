#!/usr/bin/env python3
"""Measures what collision_resolveMapWalls (wallcollide.s) reads across code that it does not own.

    python3 /hasmtrace/wallprobe.py ROM FRAMES EMUMODE

It runs as divprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, the working directory /opt/m64p, EMUMODE 0 or 1. It reads RAM through DebugMemGetPointer(RDRAM)
and the float registers through the COP1 single pointers. Breakpoints:

- 0x150AB1F0, the entry: the current map (gCurMap), arg4 (the word at 0x10($sp)) and $ra.
- 0x150AB2C4, after `jal actor_computeSize`: $f12 and $f14 against the words that the routine saved at 0x40 and
  0x44($sp) before the call. The routine reads $f12 and $f14 again on the map-2 path.
- 0x150A64F0, in collision_findPropsBelow after its `jal collision_findPropsInBox`, and 0x150AB320, after `jal
  collision_findPropsBelow`: $v0, which the routine takes as the count of props.
- 0x150AB3E4 and 0x150AB74C: the routine's writes of the frame word 0x144($sp) (map 3 only).
- 0x150ABAA4, `sb $t2, 0x275($t1)`: the byte of 0x144($sp) that goes into actor->touching_char. On the map-2
  path the routine never wrote that word in this call. The value is compared with the last value that the
  routine itself wrote at the same address.
- 0x150ABA00 and 0x150ABA08, around `jal math_triCubeOverlap`: $f23 to $f31, which the routine reads after it.
- 0x150AB7DC, the delay slot of the step test of a leaf list (it runs only for a step byte), and 0x150AB8BC and
  0x150AB6E8, the writes of 0x64($sp): a step before the first write uses a stale frame word.

It prints a summary and one line for each sample that differs. It changes no game code and no state.
"""
import ctypes as C
import os
import sys
import tempfile

ENTRY, AFTER_SIZE, PB_INNER, AFTER_PB = 0x150AB1F0, 0x150AB2C4, 0x150A64F0, 0x150AB320
W144_ZERO, W144, STORE275 = 0x150AB3E4, 0x150AB74C, 0x150ABAA4
TRI_BEFORE, TRI_AFTER = 0x150ABA00, 0x150ABA08
STEP, W64_MAP, W64_PROP = 0x150AB7DC, 0x150AB8BC, 0x150AB6E8
CUR_MAP = 0x800DBE50
POINTS = (ENTRY, AFTER_SIZE, PB_INNER, AFTER_PB, W144_ZERO, W144, STORE275, TRI_BEFORE, TRI_AFTER, STEP, W64_MAP,
          W64_PROP)


def main():
    rom, frames, emumode = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    sys.path.insert(0, "/dyntrace")
    import m64run

    out = tempfile.mkdtemp(prefix="wallprobe-")
    m64dir = os.path.join(out, ".m64p")
    os.makedirs(m64dir)
    os.symlink("/opt/m64p/libmupen64plus-dbg.so.2", os.path.join(m64dir, "libmupen64plus.so.2"))
    core = m64run.Core(m64dir, out)
    lib = core.lib
    for k, v in (("R4300Emulator", emumode), ("OnScreenDisplay", False), ("DisableExtraMem", False),
                 ("EnableDebugger", True), ("RandomizeInterrupt", False), ("SaveSRAMPath", out),
                 ("SaveStatePath", out)):
        core.set("Core", k, v)
    for k, v in (("ScreenWidth", 320), ("ScreenHeight", 240), ("Fullscreen", False)):
        core.set("Video-General", k, v)
    data = open(rom, "rb").read()
    rc = core.cmd(m64run.CMD_ROM_OPEN, len(data), C.create_string_buffer(data, len(data)))
    if rc:
        raise SystemExit("ROM_OPEN: " + m64run.err(rc))
    core.attach("/opt/m64p", "mupen64plus-video-rice.so", m64run.PLUGIN_GFX)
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

    lib.DebugGetCPUDataPtr.restype = C.c_void_p
    st = {"frame": 0, "regs": None, "fpr": None, "ram": None, "calls": {}, "callers": {}, "size": [0, 0],
          "pb": [0, 0], "inner": None, "last144": {}, "store": {}, "stale": [0, 0, 0], "tri": [0, 0],
          "fbefore": None, "step": [0, 0], "w64": False, "lines": 0}

    def word(a):
        return st["ram"][(a & 0x7FFFFF) >> 2]

    def freg(i):
        return C.c_uint32.from_address(st["fpr"][i]).value

    def note(text):
        if st["lines"] < 40:
            print("wallprobe: frame %d: %s" % (st["frame"], text), flush=True)
        st["lines"] += 1

    @C.CFUNCTYPE(None)
    def on_init():
        lib.DebugSetRunState(2)
        for a in POINTS:
            lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(a, a, 0x09)))

    @C.CFUNCTYPE(None, C.c_uint)
    def on_update(pc):
        if st["regs"] is None:
            st["regs"] = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(2))
            st["fpr"] = (C.c_void_p * 32).from_address(lib.DebugGetCPUDataPtr(7))
            st["ram"] = core.rdram()
        r = st["regs"]
        sp = r[29] & 0xFFFFFFFF
        if pc == ENTRY:
            key = (word(CUR_MAP), word(sp + 0x10))
            st["calls"][key] = st["calls"].get(key, 0) + 1
            ra = r[31] & 0xFFFFFFFF
            st["callers"][ra] = st["callers"].get(ra, 0) + 1
            st["w64"] = False
        elif pc == AFTER_SIZE:
            same = freg(12) == word(sp + 0x40) and freg(14) == word(sp + 0x44)
            st["size"][0 if same else 1] += 1
            if not same:
                note("f12 %08X f14 %08X after actor_computeSize, %08X %08X before" %
                     (freg(12), freg(14), word(sp + 0x40), word(sp + 0x44)))
        elif pc == PB_INNER:
            st["inner"] = r[2] & 0xFFFFFFFF
        elif pc == AFTER_PB:
            v0 = r[2] & 0xFFFFFFFF
            st["pb"][0 if v0 == st["inner"] else 1] += 1
            if v0 != st["inner"]:
                note("v0 %08X after collision_findPropsBelow, %s from collision_findPropsInBox" % (v0, st["inner"]))
        elif pc == W144_ZERO:
            st["last144"][sp + 0x144] = 0
        elif pc == W144:
            st["last144"][sp + 0x144] = r[13] & 0xFFFFFFFF
        elif pc == STORE275:
            s1, t2, t1 = r[17] & 0xFFFFFFFF, r[10] & 0xFFFFFFFF, r[9] & 0xFFFFFFFF
            kind = "map3" if s1 == 0 else "props"
            st["store"][kind] = st["store"].get(kind, 0) + 1
            if s1 != 0:
                last = st["last144"].get(sp + 0x144)
                st["stale"][0 if last == t2 else 1 if last is not None else 2] += 1
                note("props path: touching_char of %08X gets %08X from 0x144($sp) %08X; last write there %s" %
                     (t1, t2, sp + 0x144, "none" if last is None else "%08X" % last))
        elif pc == TRI_BEFORE:
            st["fbefore"] = [freg(i) for i in range(23, 32)]
        elif pc == TRI_AFTER:
            same = [freg(i) for i in range(23, 32)] == st["fbefore"]
            st["tri"][0 if same else 1] += 1
            if not same:
                note("$f23-$f31 changed across math_triCubeOverlap")
        elif pc == STEP:
            st["step"][0 if st["w64"] else 1] += 1
        elif pc in (W64_MAP, W64_PROP):
            st["w64"] = True
        lib.DebugSetRunState(2)
        lib.DebugStep()

    @C.CFUNCTYPE(None)
    def on_vi():
        pass

    lib.DebugSetCallbacks(on_init, on_update, on_vi)

    @m64run.FRAMEFUNC
    def on_frame(n):
        if st["frame"] == 0:
            off = C.c_int(0)
            core.cmd(m64run.CMD_CORE_STATE_SET, m64run.CORE_SPEED_LIMITER, C.byref(off))
        st["frame"] = n
        if n >= frames:
            core.cmd(m64run.CMD_STOP)

    core.cmd(m64run.CMD_SET_FRAME_CALLBACK, 0, C.cast(on_frame, C.c_void_p))
    core.cmd(m64run.CMD_EXECUTE)
    print("wallprobe: stopped at frame %d" % st["frame"])
    for (cur, arg4), n in sorted(st["calls"].items()):
        print("wallprobe: map %d, arg4 %d: %d calls" % (cur, arg4, n))
    for ra, n in sorted(st["callers"].items()):
        print("wallprobe: caller ra %08X: %d calls" % (ra, n))
    print("wallprobe: f12/f14 after actor_computeSize: %d equal, %d differ" % tuple(st["size"]))
    print("wallprobe: v0 after collision_findPropsBelow: %d equal to collision_findPropsInBox's, %d differ"
          % tuple(st["pb"]))
    print("wallprobe: touching_char stores: %s; props path: %d equal to the routine's last write of the slot, "
          "%d not, %d with no earlier write" % (st["store"], *st["stale"]))
    print("wallprobe: f23-f31 across math_triCubeOverlap: %d equal, %d differ" % tuple(st["tri"]))
    print("wallprobe: list steps: %d after a write of 0x64($sp), %d before (stale)" % tuple(st["step"]))


if __name__ == "__main__":
    main()
