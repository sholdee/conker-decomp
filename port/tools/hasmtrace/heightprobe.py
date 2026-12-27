#!/usr/bin/env python3
"""Measures the register hazards and the paths of collision_getTriHeightAt (groundquery.s) in the attract run.

    python3 /hasmtrace/heightprobe.py ROM FRAMES EMUMODE

It runs as divprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, the working directory /opt/m64p, EMUMODE 0 or 1. Breakpoints:

- 0x150A3FC4, the entry: the caller ($ra), $s5, $s6, $s7, $fp and $gp, the third and fourth arguments ($a2, the
  vertex pointers, and $a3, the vertices) and the out pointer (0x10($sp)).
- 0x150A3FE0, `bnez $a3`: x and z after cvt.w.s ($a0, $a1), and which path the routine takes.
- 0x150A4174, 0x150A41E4, 0x150A4280 and 0x150A433C, the four `div`s: a divisor of 0, and -2^31 / -1.
- 0x150A3FBC, the return when a doubleword of the vertices is 0 (before the routine saves $s5 to $fp).
- 0x150A43D0, the other return, after the routine restores $s5 to $fp from $f1 to $f4: $v0 (0 or the out pointer),
  and whether $s5, $s6, $s7 and $fp equal their values at the entry. The routine keeps them in odd and even FPU
  registers; with FR=1, a thread switch that does not save the odd ones would change $s5 and $s7.

It changes no game code and no state.
"""
import ctypes as C
import os
import sys
import tempfile

ENTRY, BRANCH, EARLY, RETURN = 0x150A3FC4, 0x150A3FE0, 0x150A3FBC, 0x150A43D0
DIVS = {0x150A4174: (15, 14), 0x150A41E4: (15, 14), 0x150A4280: (15, 14), 0x150A433C: (11, 30)}  # dividend, divisor
POINTS = (ENTRY, BRANCH, EARLY, RETURN) + tuple(DIVS)
CPU_REG = 2


def count(d, k):
    d[k] = d.get(k, 0) + 1


def s32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v & 0x80000000 else v


def main():
    rom, frames, emumode = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    sys.path.insert(0, "/dyntrace")
    import m64run

    out = tempfile.mkdtemp(prefix="heightprobe-")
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
    lib.DebugBreakpointCommand.restype = C.c_int
    st = {"frame": 0, "regs": None, "ram": None, "calls": 0, "callers": {}, "a2": {}, "a3_zero": 0, "gp": {},
          "path": {}, "early": 0, "ret_v0": {}, "saved_ok": 0, "saved_bad": 0, "div0": {}, "divovf": 0,
          "divs": 0, "maxabs": 0, "first": None, "saved": None, "out": None}

    def word(a):
        return st["ram"][(a & 0x7FFFFF) >> 2]

    @C.CFUNCTYPE(None)
    def on_init():
        lib.DebugSetRunState(2)
        for a in POINTS:
            lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(a, a, 0x09)))

    @C.CFUNCTYPE(None, C.c_uint)
    def on_update(pc):
        if st["regs"] is None:
            st["regs"] = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(CPU_REG))
            st["ram"] = core.rdram()
        r = st["regs"]
        reg = lambda i: r[i] & 0xFFFFFFFF  # noqa: E731
        if pc == ENTRY:
            st["calls"] += 1
            count(st["callers"], reg(31))
            count(st["gp"], reg(28))
            count(st["a2"], "NULL" if reg(6) == 0 else "pointer")
            st["a3_zero"] += reg(7) == 0
            st["saved"] = (reg(21), reg(22), reg(23), reg(30))
            st["out"] = word(reg(29) + 0x10)
            if st["first"] is None:
                st["first"] = "frame %d: ra %08X a2 %08X a3 %08X out %08X" % (st["frame"], reg(31), reg(6), reg(7),
                                                                          st["out"])
        elif pc == BRANCH:
            st["maxabs"] = max(st["maxabs"], abs(s32(reg(4))), abs(s32(reg(5))))
            count(st["path"], "vertices ($a3)" if reg(7) else "vertex pointers ($a2)")
        elif pc in DIVS:
            st["divs"] += 1
            n, d = DIVS[pc]
            if reg(d) == 0:
                count(st["div0"], "%08X" % pc)
            if reg(d) == 0xFFFFFFFF and reg(n) == 0x80000000:
                st["divovf"] += 1
        elif pc == EARLY:
            st["early"] += 1
        elif pc == RETURN:
            v0 = reg(2)
            count(st["ret_v0"], "0" if v0 == 0 else ("out" if v0 == st["out"] else "%08X" % v0))
            if (reg(21), reg(22), reg(23), reg(30)) == st["saved"]:
                st["saved_ok"] += 1
            else:
                st["saved_bad"] += 1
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
    h = lambda d: {("%08X" % k if isinstance(k, int) and k > 0xFFFF else k): v for k, v in sorted(d.items())}  # noqa
    print("heightprobe: %d frames, %d calls, first %s" % (st["frame"], st["calls"], st["first"]))
    print("heightprobe: callers %s; $gp at entry %s" % (h(st["callers"]), h(st["gp"])))
    print("heightprobe: $a2 %s; $a3 NULL %d; path %s; largest |x|, |z| after cvt.w.s %d" % (
        st["a2"], st["a3_zero"], st["path"], st["maxabs"]))
    print("heightprobe: early returns (a zero doubleword) %d; returns after the restore: $v0 %s" % (
        st["early"], st["ret_v0"]))
    print("heightprobe: $s5, $s6, $s7, $fp at the return: equal %d, changed %d" % (st["saved_ok"], st["saved_bad"]))
    print("heightprobe: %d divisions; by zero %s; -2^31 / -1: %d" % (st["divs"], st["div0"], st["divovf"]))


if __name__ == "__main__":
    main()
