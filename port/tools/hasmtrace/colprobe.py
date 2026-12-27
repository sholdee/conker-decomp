#!/usr/bin/env python3
"""Measures the fog alpha that actor_getDrawColours reads past col[3] of shadow_renderSilhouette.

    python3 /hasmtrace/colprobe.py ROM FRAMES EMUMODE OUT

It runs as divprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, the working directory /opt/m64p, EMUMODE 0 or 1. OUT is a file for the list of calls, one line for
each call: the VI frame, the object index, the expected value and the value read. Breakpoints:

- 0x1502CCFC, the entry of actor_emitModel: the mode (sp+24), the colour pointer (sp+20) and the caller ($ra).
  Every caller with mode 3 is counted.
- 0x1518511C, the `jal actor_getAlpha` of shadow_renderSilhouette: $t0, and lod as the C computes it from the
  object ($s1): current_lod (+456), plus 1 when playernumber (+295) is 0xFF. The delay slot stores $t0 at sp+212.
- 0x1502CCC4, `lw $t3, 12($a3)` of actor_getDrawColours: the read of colour[3]. For a call from
  shadow_renderSilhouette, $a3 is sp+200 of its frame, so the read is the word at sp+212.

It changes no game code and no state.
"""
import ctypes as C
import os
import sys
import tempfile

EMIT, SPILL, READ = 0x1502CCFC, 0x1518511C, 0x1502CCC4
SILHOUETTE_RET = 0x15185154  # $ra of the call of actor_emitModel in shadow_renderSilhouette
OBJ_BASE, OBJ_SIZE = 0x800CC2D0, 812  # movement_obj
CPU_REG = 2


def count(d, k):
    d[k] = d.get(k, 0) + 1


def main():
    rom, frames, emumode, outfile = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
    sys.path.insert(0, "/dyntrace")
    import m64run

    out = tempfile.mkdtemp(prefix="colprobe-")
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
    st = {"frame": 0, "regs": None, "ram": None, "mode3": {}, "modes": {}, "pending": None, "rows": [],
          "equal": 0, "differ": 0, "t0_ne_lod": 0, "values": {}, "unmatched": 0}

    def word(a):
        return st["ram"][(a & 0x7FFFFF) >> 2]

    def byte(a):
        return (word(a & ~3) >> (8 * (3 - (a & 3)))) & 0xFF

    def kseg0(a):
        return 0x80000000 <= a < 0x80800000

    @C.CFUNCTYPE(None)
    def on_init():
        lib.DebugSetRunState(2)
        for a in (EMIT, SPILL, READ):
            lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(a, a, 0x09)))

    @C.CFUNCTYPE(None, C.c_uint)
    def on_update(pc):
        if st["regs"] is None:
            st["regs"] = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(CPU_REG))
            st["ram"] = core.rdram()
        r = st["regs"]
        reg = lambda i: r[i] & 0xFFFFFFFF  # noqa: E731
        sp = reg(29)
        if pc == EMIT and kseg0(sp):
            mode = word(sp + 24)
            count(st["modes"], mode)
            if mode == 3:
                count(st["mode3"], reg(31))
        elif pc == SPILL and kseg0(sp):
            obj = reg(17)
            index = (obj - OBJ_BASE) // OBJ_SIZE
            lod = byte(obj + 456) + (1 if byte(obj + 295) == 0xFF else 0)
            st["t0_ne_lod"] += reg(8) != lod
            st["pending"] = (sp + 200, index, lod, reg(8))
        elif pc == READ and st["pending"] is not None and reg(7) == st["pending"][0]:
            _, index, lod, t0 = st["pending"]
            value = word(reg(7) + 12)
            st["pending"] = None
            st["rows"].append("%d %d %d %d" % (st["frame"], index, lod, value))
            count(st["values"], value)
            if value == lod:
                st["equal"] += 1
            else:
                st["differ"] += 1
        elif pc == READ and st["pending"] is not None:
            st["unmatched"] += 1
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
    with open(outfile, "w") as f:
        f.write("# VI frame, object index, lod, the word at sp+212 that actor_getDrawColours reads\n")
        f.write("\n".join(st["rows"]) + "\n")
    h = lambda d: {("%08X" % k if k > 0xFFFF else k): v for k, v in sorted(d.items())}  # noqa: E731
    print("colprobe: %d frames; modes of actor_emitModel %s; callers with mode 3 %s" % (
        st["frame"], h(st["modes"]), h(st["mode3"])))
    print("colprobe: %d reads of colour[3] from shadow_renderSilhouette: equal to lod %d, other %d; $t0 other than "
          "lod at the spill %d; values %s; reads with another colour while a call was pending %d" % (
              len(st["rows"]), st["equal"], st["differ"], st["t0_ne_lod"], h(st["values"]), st["unmatched"]))


if __name__ == "__main__":
    main()
