#!/usr/bin/env python3
"""Measures what anim_buildBoneMatrices (bonematrices.s, bonemtxeval.s) reads and which of its paths run.

    python3 /hasmtrace/animprobe.py ROM FRAMES EMUMODE [DUMP]

It runs as divprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, the working directory /opt/m64p, EMUMODE 0 or 1. Breakpoints:

- 0x150A81D0, the entry: the caller ($ra), no AnimInstance ($a2 0), no frame data, a remap, the blend timer, and
  numParts (0x10($sp)) against the channel counts of both headers (header[0][1], header[1][1]). The routine writes
  (n - 1) * 3 values for n channels and reads numParts * 3, so numParts must be at most n - 1. With DUMP, the lower
  4 MB of RDRAM at the first call go to DUMP, big-endian (the form of port/tools/valuecheck.py's --ref-ram), and
  the arguments are printed.
- 0x150A94F0, `beq $s4, $s6` (is the parent the bone just built?): $s6 is -1 at each test, so the path that keeps
  the parent in registers (.L150A9538) never runs. 0x150A9538 counts that path.
- 0x150A9750, a handler of the remap: its index ($s3 / 8) and the two words of its table entry (gAnimModAngle +
  8 * index): the function and the flag. 0x150A997C counts the `jr $s1` of an entry with the flag 0.

It prints a summary. It changes no game code and no state.
"""
import ctypes as C
import os
import struct
import sys
import tempfile

ENTRY, PARENT_TEST, REG_PARENT, HANDLER, JR_PATH = 0x150A81D0, 0x150A94F0, 0x150A9538, 0x150A9750, 0x150A997C
MOD_ANGLE = 0x8008857C
POINTS = (ENTRY, PARENT_TEST, REG_PARENT, HANDLER, JR_PATH)


def main():
    rom, frames, emumode = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    dump = sys.argv[4] if len(sys.argv) > 4 else None
    sys.path.insert(0, "/dyntrace")
    import m64run

    out = tempfile.mkdtemp(prefix="animprobe-")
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
    st = {"frame": 0, "regs": None, "ram": None, "calls": 0, "callers": {}, "noanim": 0, "noframe": 0, "remap": 0,
          "blend": 0, "parts_over": 0, "chan_differ": 0, "tests": 0, "s6_not_m1": 0, "reg_parent": 0,
          "handlers": {}, "jr": 0, "dumped": False}

    def word(a):
        return st["ram"][(a & 0x7FFFFF) >> 2]

    def byte(a):
        return (word(a & ~3) >> (8 * (3 - (a & 3)))) & 0xFF

    def half(a):
        return (word(a & ~3) >> (16 if a & 2 == 0 else 0)) & 0xFFFF

    @C.CFUNCTYPE(None)
    def on_init():
        lib.DebugSetRunState(2)
        for a in POINTS:
            lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(a, a, 0x09)))

    @C.CFUNCTYPE(None, C.c_uint)
    def on_update(pc):
        if st["regs"] is None:
            st["regs"] = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(2))
            st["ram"] = core.rdram()
        r = st["regs"]
        reg = lambda i: r[i] & 0xFFFFFFFF  # noqa: E731
        if pc == ENTRY:
            st["calls"] += 1
            st["callers"][reg(31)] = st["callers"].get(reg(31), 0) + 1
            sp, anim = reg(29), reg(6)
            parts, remap = word(sp + 0x10), word(sp + 0x18)
            st["remap"] += remap != 0
            if anim == 0:
                st["noanim"] += 1
            else:
                n0, n1 = byte(anim + 0x41), byte(anim + 0x211)
                timer = half(anim + 0x3C)
                timer -= 0x10000 if timer & 0x8000 else 0
                st["noframe"] += word(anim + 0x30) == 0
                st["blend"] += timer > 0
                st["parts_over"] += parts > n0 - 1 or (timer > 0 and parts > n1 - 1)
                st["chan_differ"] += timer > 0 and n0 != n1
            if dump and not st["dumped"]:
                st["dumped"] = True
                with open(dump, "wb") as f:
                    f.write(b"".join(struct.pack(">I", st["ram"][i]) for i in range(0x100000)))
                print("animprobe: first call, frame %d: a0 %08X a1 %08X a2 %08X a3 %08X numParts %d arg5 %08X "
                      "remap %08X scale %08X ra %08X" % (st["frame"], reg(4), reg(5), anim, reg(7), parts,
                                                          word(sp + 0x14), remap, word(sp + 0x1C), reg(31)),
                      flush=True)
                if anim:
                    print("animprobe: frameBuf[0] %08X, nextFrameOffset %d, header[0][1] %d, header[0][5] %d" % (
                        word(anim + 0x30), byte(anim + 0x38), byte(anim + 0x41), byte(anim + 0x45)), flush=True)
        elif pc == PARENT_TEST:
            st["tests"] += 1
            st["s6_not_m1"] += reg(22) != 0xFFFFFFFF
        elif pc == REG_PARENT:
            st["reg_parent"] += 1
        elif pc == HANDLER:
            k = reg(19) >> 3
            key = (k, word(MOD_ANGLE + 8 * k), word(MOD_ANGLE + 8 * k + 4))
            st["handlers"][key] = st["handlers"].get(key, 0) + 1
        elif pc == JR_PATH:
            st["jr"] += 1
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
    print("animprobe: %d frames, %d calls, callers %s" % (
        st["frame"], st["calls"], {"%08X" % k: v for k, v in sorted(st["callers"].items())}))
    print("animprobe: no AnimInstance %d, no frame data %d, a remap %d, blend timer > 0 %d" % (
        st["noanim"], st["noframe"], st["remap"], st["blend"]))
    print("animprobe: numParts above a header's channels - 1: %d; blend with other channel counts: %d" % (
        st["parts_over"], st["chan_differ"]))
    print("animprobe: parent tests %d, $s6 not -1 at %d, the register parent path %d" % (
        st["tests"], st["s6_not_m1"], st["reg_parent"]))
    print("animprobe: handlers (index, function, flag): %s; jr path %d" % (
        {"%d %08X %d" % k: v for k, v in sorted(st["handlers"].items())}, st["jr"]))


if __name__ == "__main__":
    main()
