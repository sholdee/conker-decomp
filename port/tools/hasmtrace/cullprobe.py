#!/usr/bin/env python3
"""Measures what gfx_copyLevelDlCulled (cullleveldl.s) reads across code that it does not own, and its data.

    python3 /hasmtrace/cullprobe.py ROM FRAMES EMUMODE [OUTDIR]

It runs as divprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, the working directory /opt/m64p, EMUMODE 0 or 1. Breakpoints:

- 0x150A5378, the entry: the caller ($ra), $gp, $t9, the Status register (bit 26 is FR), the view mask (the sixth
  argument, 0x14($sp)), and the size of the face flag table (gShadowFaceFlagsEnd - gShadowFaceFlags), which the
  clear loop needs to be a multiple of 8. With OUTDIR, the lower 4 MB of RDRAM at the first call go to
  OUTDIR/entry.bin, big-endian (the form of port/tools/valuecheck.py's --ref-ram).
- 0x150A55B8, a leaf of the quad tree: the first leaf of each call only (the breakpoint is enabled at the entry and
  disabled at its first hit). The first byte of its face list: below 0x80 it is a step from $gp, which the routine
  has from its caller.
- 0x150A5838, after the `sdc1 $f4` of the flush (0x150A5830, done when $t4 has a bit other than bit 0): the
  doubleword that it stored. With 64-bit registers (FR=1) it is the G_RDPPIPESYNC that the routine put in $f4
  (0xE7000000 00000000). With FR=0, $f5 would be the high word of $f4, the later `dmtc1 $zero, $f5` would clear it,
  and it would be 0.
- 0x150A58F0, after the `sdc1 $f1` (0x150A58E8, done when $s7 holds a G_LOADTLUT): the doubleword that it stored,
  0xE6000000 00000000 (G_RDPLOADSYNC) or 0, for the same reason.
- 0x150A59B8 and 0x150A59EC, a G_SETTILE or a G_SETTILESIZE: the tile byte (byte 4 of the command), which the
  routine uses as an index of its frame with no bound.
- 0x150A5AB0, the return: the values of the face flag bytes (the signed loads of 0x150A570C, 0x150A5710 and
  0x150A5740 differ only for a byte of 0x80 or more). With OUTDIR, the RDRAM at the first return goes to
  OUTDIR/return.bin, and the start and end of the list that it wrote are printed.

It changes no game code and no state.
"""
import ctypes as C
import os
import struct
import sys
import tempfile

ENTRY, LEAF, PIPESYNC, LOADSYNC, SETTILE, SETTILESIZE, RETURN = (0x150A5378, 0x150A55B8, 0x150A5838, 0x150A58F0,
                                                                 0x150A59B8, 0x150A59EC, 0x150A5AB0)
FLAGS, FLAGS_END = 0x800D3668, 0x800D366C
POINTS = (ENTRY, LEAF, PIPESYNC, LOADSYNC, SETTILE, SETTILESIZE, RETURN)
CPU_REG, CPU_COP0 = 2, 5


def count(d, k):
    d[k] = d.get(k, 0) + 1


def main():
    rom, frames, emumode = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    outdir = sys.argv[4] if len(sys.argv) > 4 else None
    sys.path.insert(0, "/dyntrace")
    import m64run

    out = tempfile.mkdtemp(prefix="cullprobe-")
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
    st = {"frame": 0, "regs": None, "ram": None, "calls": 0, "callers": {}, "gp": {}, "t9": 0, "fr": {},
          "mask": {}, "flagsize": {}, "leaf_first": {}, "leaf_gp_step": 0, "pipesync": {}, "loadsync": {},
          "tile": {}, "flagvals": {}, "entry_a1": 0, "dumped": False, "returned": False, "leaf_idx": None,
          "first_leaf": False}

    def word(a):
        return st["ram"][(a & 0x7FFFFF) >> 2]

    def byte(a):
        return (word(a & ~3) >> (8 * (3 - (a & 3)))) & 0xFF

    def dword(a):
        return (word(a) << 32) | word(a + 4)

    def dump(name):
        with open(os.path.join(outdir, name), "wb") as f:
            f.write(b"".join(struct.pack(">I", st["ram"][i]) for i in range(0x100000)))

    @C.CFUNCTYPE(None)
    def on_init():
        lib.DebugSetRunState(2)
        for a in POINTS:
            idx = lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(a, a, 0x09)))
            if a == LEAF:
                st["leaf_idx"] = idx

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
            cop0 = (C.c_uint32 * 32).from_address(lib.DebugGetCPUDataPtr(CPU_COP0))
            count(st["fr"], (cop0[12] >> 26) & 1)
            sp = reg(29)
            count(st["mask"], word(sp + 0x14))
            count(st["flagsize"], word(FLAGS_END) - word(FLAGS))
            st["entry_a1"] = reg(5)
            st["first_leaf"] = True
            lib.DebugBreakpointCommand(6, st["leaf_idx"], None)
            if outdir and not st["dumped"]:
                st["dumped"] = True
                dump("entry.bin")
                print("cullprobe: first call, frame %d: a0 %08X a1 %08X a2 %08X mask %08X ra %08X gp %08X" % (
                    st["frame"], reg(4), reg(5), reg(6), word(sp + 0x14), reg(31), reg(28)), flush=True)
        elif pc == LEAF:
            if st["first_leaf"]:
                st["first_leaf"] = False
                lib.DebugBreakpointCommand(7, st["leaf_idx"], None)
                b = byte(reg(15))  # $t7: the face list
                count(st["leaf_first"], "step" if b < 0x80 and b != 0 else ("end" if b == 0 else "index"))
                st["leaf_gp_step"] += b < 0x80 and b != 0 and reg(28) != 0
        elif pc == PIPESYNC:
            if reg(12):  # $t4 after the andi: the sdc1 ran
                count(st["pipesync"], dword(reg(5)))
        elif pc == LOADSYNC:
            if reg(23):  # $s7: the sdc1 ran
                count(st["loadsync"], dword(reg(5) + 0x38))
        elif pc in (SETTILE, SETTILESIZE):
            count(st["tile"], byte(reg(4) - 4))
        elif pc == RETURN:
            lo, hi = word(FLAGS), word(FLAGS_END)
            for a in range(lo, hi):
                count(st["flagvals"], byte(a))
            if outdir and not st["returned"]:
                st["returned"] = True
                dump("return.bin")
                print("cullprobe: first return, frame %d: list %08X to %08X (%d commands), flags %08X to %08X" % (
                    st["frame"], st["entry_a1"], reg(5), (reg(5) - st["entry_a1"]) // 8, lo, hi), flush=True)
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
    print("cullprobe: %d frames, %d calls, callers %s" % (st["frame"], st["calls"], h(st["callers"])))
    print("cullprobe: $gp at entry %s; Status.FR %s; view mask %s; flag table sizes %s" % (
        h(st["gp"]), st["fr"], h(st["mask"]), h(st["flagsize"])))
    print("cullprobe: first byte of the first leaf: %s; a step with $gp not 0: %d" % (st["leaf_first"],
                                                                                    st["leaf_gp_step"]))
    print("cullprobe: sdc1 $f4 stored %s" % {"%016X" % k: v for k, v in st["pipesync"].items()})
    print("cullprobe: sdc1 $f1 stored %s" % {"%016X" % k: v for k, v in st["loadsync"].items()})
    print("cullprobe: tile bytes %s; face flag values at the return %s" % (st["tile"], st["flagvals"]))


if __name__ == "__main__":
    main()
