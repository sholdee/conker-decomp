#!/usr/bin/env python3
"""Measures the quotient of the division by zero in collision_gatherGroundTris.

    python3 /hasmtrace/divprobe.py ROM FRAMES EMUMODE

It runs inside the conker-emu-hasmtrace image, with port/tools/hasmtrace mounted at /hasmtrace and the working
directory /opt/m64p, as hasmtrace.sh runs hasmtrace.py (same core, same settings). There is no wrapper script.
EMUMODE must be 0 or 1, because breakpoints work only in those modes. Breakpoints:

- 0x150A3EE4, `div $s3, $fp`: the dividend (yLong - yShort) << 8, the divisor xLong - xShort, x - xShort
  ($a0 - $s6) and yShort ($s5).
- 0x150A3EF8, `mult $s0, $fp`: after `mflo $fp`, so $fp is the quotient that the core gave.
- 0x150A3F30, `sw $s5, 0x0($t2)`: the height that the routine stores.

It prints one line for each division by zero, with the frame. It changes no game code and no state.
"""
import ctypes as C
import os
import sys
import tempfile

DIV, AFTER, STORE = 0x150A3EE4, 0x150A3EF8, 0x150A3F30


def s32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v & 0x80000000 else v


def main():
    rom, frames, emumode = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    sys.path.insert(0, "/dyntrace")
    import m64run

    out = tempfile.mkdtemp(prefix="divprobe-")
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
    st = {"frame": 0, "regs": None, "pending": None, "divs": 0}

    @C.CFUNCTYPE(None)
    def on_init():
        lib.DebugSetRunState(2)
        for a in (DIV, AFTER, STORE):
            lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(a, a, 0x09)))

    @C.CFUNCTYPE(None, C.c_uint)
    def on_update(pc):
        r = st["regs"]
        if r is None:
            r = st["regs"] = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(2))
        if pc == DIV:
            st["divs"] += 1
            st["pending"] = None
            if s32(r[30]) == 0:
                st["pending"] = {"dividend": s32(r[19]), "dx": s32(r[4]) - s32(r[22]), "yShort": s32(r[21])}
        elif pc == AFTER and st["pending"] is not None:
            st["pending"]["q"] = s32(r[30])
        elif pc == STORE and st["pending"] is not None:
            p = st["pending"]
            print("divprobe: frame %d: dividend %d, divisor 0, x - xShort %d, yShort %d, quotient %d, stored %d"
                  % (st["frame"], p["dividend"], p["dx"], p["yShort"], p.get("q"), s32(r[21])), flush=True)
            st["pending"] = None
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
    print("divprobe: stopped at frame %d, %d divisions at 0x%08X" % (st["frame"], st["divs"], DIV), flush=True)


if __name__ == "__main__":
    main()
