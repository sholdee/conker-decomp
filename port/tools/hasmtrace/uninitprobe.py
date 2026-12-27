#!/usr/bin/env python3
"""Measures what two reads of uninitialized locals get on the N64 (port/tools/uninitscan.py).

    python3 /hasmtrace/uninitprobe.py ROM FRAMES EMUMODE OUT

It runs as colprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, the working directory /opt/m64p, EMUMODE 0 or 1. OUT is a file with one line for each call: the VI
frame, the site and the values read. Breakpoints:

- 0x1512BEBC, the `jal collision_resolveActorWalls` of camera_collide. $a3 is `&probe`, a local Actor that
  camera_collide does not clear. The callees read `type` (+0, which camera_collide writes), `character_type`
  (+4), `drawtype` (+5), `inwater` (+173) and `noshove` (+248).
- 0x100158C0, the `jal n_alEvtqPostEvent` of _n_sndpVoiceHandler. $a1 is `&event` (sp+28). Only `type` is
  written. _removeEvents later compares `state` (+4) with a sound's record.

It changes no game code and no state.
"""
import ctypes as C
import os
import sys
import tempfile

CAMERA, SOUND = 0x1512BEBC, 0x100158C0
CPU_REG = 2


def count(d, k):
    d[k] = d.get(k, 0) + 1


def main():
    rom, frames, emumode, outfile = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
    sys.path.insert(0, "/dyntrace")
    import m64run

    out = tempfile.mkdtemp(prefix="uninitprobe-")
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
    st = {"frame": 0, "regs": None, "ram": None, "rows": [], "cam": {}, "snd": {}}

    def word(a):
        return st["ram"][(a & 0x7FFFFF) >> 2]

    def byte(a):
        return (word(a & ~3) >> (8 * (3 - (a & 3)))) & 0xFF

    def kseg0(a):
        return 0x80000000 <= a < 0x80800000

    @C.CFUNCTYPE(None)
    def on_init():
        lib.DebugSetRunState(2)
        for a in (CAMERA, SOUND):
            lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(a, a, 0x09)))

    @C.CFUNCTYPE(None, C.c_uint)
    def on_update(pc):
        if st["regs"] is None:
            st["regs"] = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(CPU_REG))
            st["ram"] = core.rdram()
        r = st["regs"]
        reg = lambda i: r[i] & 0xFFFFFFFF  # noqa: E731
        if pc == CAMERA and kseg0(reg(7)):
            p = reg(7)
            v = (word(p), byte(p + 4), byte(p + 5), byte(p + 173), word(p + 248))
            st["rows"].append("%d camera type=%d character_type=%d drawtype=%d inwater=%d noshove=%08X" % ((st["frame"],) + v))
            count(st["cam"], v[1:])
        elif pc == SOUND and kseg0(reg(5)):
            v = word(reg(5) + 4)
            st["rows"].append("%d sound state=%08X" % (st["frame"], v))
            count(st["snd"], v)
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
        f.write("# VI frame, site, values read\n")
        f.write("\n".join(st["rows"]) + "\n")
    print("uninitprobe: %d frames; camera_collide calls %d, values (character_type, drawtype, inwater, noshove): %s"
          % (st["frame"], sum(st["cam"].values()), {k: v for k, v in sorted(st["cam"].items())}))
    print("uninitprobe: posts of event 32: %d, values of event.state: %s" % (
        sum(st["snd"].values()), {("%08X" % k): v for k, v in sorted(st["snd"].items())}))


if __name__ == "__main__":
    main()
