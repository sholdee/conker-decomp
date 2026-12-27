#!/usr/bin/env python3
"""Measures the register hazards and the edge cases of shadow_projectLevelFaces (shadowfaces.s) in the attract run.

    python3 /hasmtrace/shadowprobe.py ROM FRAMES EMUMODE

It runs as divprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, the working directory /opt/m64p, EMUMODE 0 or 1. Breakpoints:

- 0x150A5B90, the entry: the caller ($ra), $gp, the face bitmap ($a0), out ($a1) and end ($a3), and
  gShadowFaceBitsEnd. The loop loads the word at gShadowFaceBitsEnd before its end test, so it reads one word past
  the caller's bitmap (187 words) when the last word is word 186. Whether out is at or past end at the entry.
- 0x150A613C, the entry of shadow_clipCodeVertex: whether $f16 to $f31 hold the values that the routine loaded
  (the scales, the two planes and twelve matrix elements). The routine keeps them in odd and even registers across
  the three calls; with FR=1, a thread switch that saves only the even ones would change the odd ones.
- 0x150A61B8, after `mfc1 $at, $f13`: the bits of x before the scale. The sign test reads them, so -0.0 counts as
  negative there.
- 0x150A6208, the return of shadow_clipCodeVertex: its code ($t3).
- 0x150A5DC0, after a triangle is written: whether the new out is at or past end, and by how much.
- 0x150A5DCC, the return (`or $v0, $a1, $zero`): whether $a1 is the last out before the triangle that reached end.

It changes no game code and no state.
"""
import ctypes as C
import os
import sys
import tempfile

ENTRY, CLIP, XSIGN, CLIPRET, WROTE, RETURN = 0x150A5B90, 0x150A613C, 0x150A61B8, 0x150A6208, 0x150A5DC0, 0x150A5DCC
POINTS = (ENTRY, CLIP, XSIGN, CLIPRET, WROTE, RETURN)
CPU_REG, CPU_FPR = 2, 7
SCALE_X, SCALE_Y, NEAR, FAR, BITS_END = 0x800D3680, 0x800D3684, 0x800D3688, 0x800D368C, 0x800D3694
MTX = (0x0, 0x4, 0x8, 0x10, 0x14, 0x18, 0x20, 0x24, 0x28, 0x30, 0x34, 0x38)  # $f20 to $f31


def count(d, k):
    d[k] = d.get(k, 0) + 1


def main():
    rom, frames, emumode = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    sys.path.insert(0, "/dyntrace")
    import m64run

    out = tempfile.mkdtemp(prefix="shadowprobe-")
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
    st = {"frame": 0, "regs": None, "fpr": None, "ram": None, "calls": 0, "callers": {}, "gp": {}, "words": {},
          "past": 0, "start_past_end": 0, "clips": 0, "regs_ok": 0, "regs_bad": 0, "x_neg0": 0, "x_zero": 0,
          "scale_neg": 0, "codes": {}, "writes": 0, "last": 0, "over": {}, "ret": {}, "a1": None, "first": None}

    def word(a):
        return st["ram"][(a & 0x7FFFFF) >> 2]

    def freg(i):
        return C.c_uint32.from_address(st["fpr"][i]).value

    @C.CFUNCTYPE(None)
    def on_init():
        lib.DebugSetRunState(2)
        for a in POINTS:
            lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(a, a, 0x09)))

    @C.CFUNCTYPE(None, C.c_uint)
    def on_update(pc):
        if st["regs"] is None:
            st["regs"] = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(CPU_REG))
            st["fpr"] = (C.c_void_p * 32).from_address(lib.DebugGetCPUDataPtr(CPU_FPR))
            st["ram"] = core.rdram()
        r = st["regs"]
        reg = lambda i: r[i] & 0xFFFFFFFF  # noqa: E731
        if pc == ENTRY:
            st["calls"] += 1
            count(st["callers"], reg(31))
            count(st["gp"], reg(28))
            n = (word(BITS_END) - reg(4)) // 4
            count(st["words"], n)
            st["past"] += n == 187
            st["start_past_end"] += (reg(5) ^ 0x80000000) >= (reg(7) ^ 0x80000000)
            st["a1"] = reg(5)
            if st["first"] is None:
                st["first"] = "frame %d: ra %08X bits %08X out %08X end %08X words %d" % (
                    st["frame"], reg(31), reg(4), reg(5), reg(7), n)
        elif pc == CLIP:
            st["clips"] += 1
            want = [word(SCALE_X), word(SCALE_Y), word(FAR), word(NEAR)] + [word(reg(6) + o) for o in MTX]
            if [freg(i) for i in range(16, 32)] == want:
                st["regs_ok"] += 1
            else:
                st["regs_bad"] += 1
            st["scale_neg"] += word(SCALE_X) >> 31
        elif pc == XSIGN:
            st["x_neg0"] += reg(1) == 0x80000000
            st["x_zero"] += reg(1) == 0
        elif pc == CLIPRET:
            count(st["codes"], reg(11))
        elif pc == WROTE:
            st["writes"] += 1
            t5, a3 = reg(13) ^ 0x80000000, reg(7) ^ 0x80000000
            if t5 >= a3:
                st["last"] += 1
                count(st["over"], t5 - a3)
            else:
                st["a1"] = reg(13)
        elif pc == RETURN:
            count(st["ret"], "last out" if reg(5) == st["a1"] else "%08X" % reg(5))  # $v0 = $a1 here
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
    print("shadowprobe: %d frames, %d calls, first %s" % (st["frame"], st["calls"], st["first"]))
    print("shadowprobe: callers %s; $gp at entry %s" % (h(st["callers"]), h(st["gp"])))
    print("shadowprobe: bitmap words %s; calls that read the word past 187: %d; out at or past end at entry: %d" % (
        h(st["words"]), st["past"], st["start_past_end"]))
    print("shadowprobe: %d calls of shadow_clipCodeVertex; $f16-$f31 as loaded %d, changed %d; scale x negative %d" % (
        st["clips"], st["regs_ok"], st["regs_bad"], st["scale_neg"]))
    print("shadowprobe: x before the scale: -0.0 %d times, +0.0 %d times; codes %s" % (
        st["x_neg0"], st["x_zero"], h(st["codes"])))
    print("shadowprobe: %d triangles written; %d reached end, past it by %s; returns %s" % (
        st["writes"], st["last"], st["over"], st["ret"]))


if __name__ == "__main__":
    main()
