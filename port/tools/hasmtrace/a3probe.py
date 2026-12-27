#!/usr/bin/env python3
"""Measures $a3 in collision_castRayWorld after its call of collision_selectMap.

    python3 /hasmtrace/a3probe.py ROM FRAMES EMUMODE

It runs as divprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, the working directory /opt/m64p, EMUMODE 0 or 1. Breakpoints:

- 0x150AC9C0, the entry of collision_castRayWorld: $a3 (the bits of the fourth argument) and $ra.
- 0x150ACA38, the first instruction after `jal collision_selectMap`: $a3, which the routine then tests.
- 0x150AD244, `addu $gp, $t5, $t0`: the routine sets $gp to the hit object.
- 0x150AD2CC, `lw $t0, 0x44($gp)`: the routine reads the hit object's material table through $gp.

It prints a summary, and one line for each call in which $a3 changed or $a3 is 0x80000000, and for each read
at 0x150AD2CC with no set at 0x150AD244 in the same call. It changes no game code and no state.
"""
import ctypes as C
import os
import sys
import tempfile

ENTRY, AFTER, SETGP, READGP = 0x150AC9C0, 0x150ACA38, 0x150AD244, 0x150AD2CC


def s32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v & 0x80000000 else v


def main():
    rom, frames, emumode = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    sys.path.insert(0, "/dyntrace")
    import m64run

    out = tempfile.mkdtemp(prefix="a3probe-")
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
    st = {"frame": 0, "regs": None, "calls": 0, "same": 0, "changed": 0, "neg0": 0, "zero": 0, "entry": None,
          "gpset": False, "reads": 0, "unset_reads": 0, "callers": {}}

    @C.CFUNCTYPE(None)
    def on_init():
        lib.DebugSetRunState(2)
        for a in (ENTRY, AFTER, SETGP, READGP):
            lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(a, a, 0x09)))

    @C.CFUNCTYPE(None, C.c_uint)
    def on_update(pc):
        r = st["regs"]
        if r is None:
            r = st["regs"] = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(2))
        if pc == ENTRY:
            st["calls"] += 1
            st["entry"] = r[7] & 0xFFFFFFFF
            st["gpset"] = False
            ra = r[31] & 0xFFFFFFFF
            st["callers"][ra] = st["callers"].get(ra, 0) + 1
        elif pc == AFTER:
            a3 = r[7] & 0xFFFFFFFF
            if a3 == st["entry"]:
                st["same"] += 1
            else:
                st["changed"] += 1
                print("a3probe: frame %d: a3 %08X at entry, %08X after the call" % (st["frame"], st["entry"], a3),
                      flush=True)
            if a3 == 0:
                st["zero"] += 1
            if a3 == 0x80000000:
                st["neg0"] += 1
                print("a3probe: frame %d: a3 80000000 (dx is -0.0)" % st["frame"], flush=True)
        elif pc == SETGP:
            st["gpset"] = True
        elif pc == READGP:
            st["reads"] += 1
            if not st["gpset"]:
                st["unset_reads"] += 1
                print("a3probe: frame %d: read of 0x44($gp) with $gp %08X not set to an object" %
                      (st["frame"], r[28] & 0xFFFFFFFF), flush=True)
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
    print("a3probe: stopped at frame %d: %d calls; a3 after the call equal to a3 at entry in %d, changed in %d; "
          "a3 0 in %d, 0x80000000 in %d; %d reads at 0x150AD2CC, %d with $gp not set to an object"
          % (st["frame"], st["calls"], st["same"], st["changed"], st["zero"], st["neg0"], st["reads"],
             st["unset_reads"]), flush=True)
    for ra, n in sorted(st["callers"].items()):
        print("a3probe: caller ra %08X: %d calls" % (ra, n), flush=True)


if __name__ == "__main__":
    main()
