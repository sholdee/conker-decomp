#!/usr/bin/env python3
"""Measure the private call convention and output of Zone/CodeTree/codetree.s.

    python3 /hasmtrace/codetreeprobe.py ROM FRAMES EMUMODE

Use the container, mounts and interpreter mode of divprobe.py. The probe
checks the fourth argument's stack slot and the return register of the tree
builder. It checks the wrapper's saved registers and prints checksums of the
tree records and row offsets. The probe changes no game data.
"""
import ctypes as C
from pathlib import Path
import sys
import tempfile
import zlib

ENTRY, BUILD, BUILT, RETURN = 0x150183D0, 0x15018500, 0x150186C0, 0x150184F8


def main():
    rom, frames, emumode = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    sys.path.insert(0, "/dyntrace")
    import m64run

    with tempfile.TemporaryDirectory(prefix="codetreeprobe-") as out:
        (Path(out) / "libmupen64plus.so.2").symlink_to("/opt/m64p/libmupen64plus-dbg.so.2")
        core = m64run.Core(out, out)
        lib = core.lib
        for key, value in (("R4300Emulator", emumode), ("OnScreenDisplay", False), ("DisableExtraMem", False),
                           ("EnableDebugger", True), ("RandomizeInterrupt", False), ("SaveSRAMPath", out),
                           ("SaveStatePath", out)):
            core.set("Core", key, value)
        for key, value in (("ScreenWidth", 320), ("ScreenHeight", 240), ("Fullscreen", False)):
            core.set("Video-General", key, value)
        data = Path(rom).read_bytes()
        rc = core.cmd(m64run.CMD_ROM_OPEN, len(data), C.create_string_buffer(data, len(data)))
        if rc:
            raise SystemExit("ROM_OPEN: " + m64run.err(rc))
        core.attach("/opt/m64p", "mupen64plus-video-rice.so", m64run.PLUGIN_GFX)
        for i in range(1, 5):
            sec = "Input-SDL-Control%d" % i
            core.set(sec, "version", 2.0)
            core.set(sec, "plugged", i == 1)
        sec = "Input-SDL-Control1"
        for key, value in (("mode", 0), ("device", -1), ("name", "Keyboard"), ("plugin", 1), ("mouse", False)):
            core.set(sec, key, value)
        core.attach("/opt/m64p", "mupen64plus-input-sdl.so", m64run.PLUGIN_INPUT)
        core.attach("/opt/m64p", "mupen64plus-rsp-hle.so", m64run.PLUGIN_RSP)

        class Bkp(C.Structure):
            _fields_ = [("address", C.c_uint32), ("endaddr", C.c_uint32), ("flags", C.c_uint)]

        lib.DebugGetCPUDataPtr.restype = C.c_void_p
        st = {"frame": 0, "calls": 0, "saved": (), "args": (), "slot": False, "returns": False, "used": 0}

        @C.CFUNCTYPE(None)
        def on_init():
            lib.DebugSetRunState(2)
            for addr in (ENTRY, BUILD, BUILT, RETURN):
                lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(addr, addr, 0x09)))

        @C.CFUNCTYPE(None, C.c_uint)
        def on_update(pc):
            r = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(2))
            ram = core.rdram()

            def word(addr):
                return ram[(addr & 0x7FFFFF) >> 2]

            def checksum(addr, size):
                return zlib.crc32(m64run.read_bytes(ram, addr, (size + 3) & ~3)[:size])

            if pc == ENTRY:
                st["args"] = tuple(v & 0xFFFFFFFF for v in r[4:8])
                st["saved"] = tuple(r[16:24]) + (r[29], r[31])
            elif pc == BUILD:
                st["slot"] = word(r[29] + 0x44) == st["args"][3]
                st["build_ra"] = r[31]
            elif pc == BUILT:
                st["returns"] = r[20] == st["build_ra"] and (r[20] & 0xFFFFFFFF) == 0x15018410
                st["used"] = (r[14] & 0xFFFFFFFF) - word(0x800BE5D8)
            elif pc == RETURN:
                stride, rows, _, table = st["args"]
                saved = tuple(r[16:24]) + (r[29], r[31]) == st["saved"]
                print("codetreeprobe: frame %d: stride %d rows %d, argument slot %s, s4 return %s, saved %s, "
                      "tree %d/%d bytes CRC %08X, rows CRC %08X" % (
                          st["frame"], stride, rows, st["slot"], st["returns"], saved, st["used"], word(table),
                          checksum(word(0x800BE5D8), st["used"]), checksum(word(0x800BE5D4), 4 * rows)), flush=True)
                st["calls"] += 1
            lib.DebugSetRunState(2)
            lib.DebugStep()

        @C.CFUNCTYPE(None)
        def on_vi():
            pass

        @m64run.FRAMEFUNC
        def on_frame(n):
            if st["frame"] == 0:
                core.cmd(m64run.CMD_CORE_STATE_SET, m64run.CORE_SPEED_LIMITER, C.byref(C.c_int(0)))
            st["frame"] = n
            if n >= frames:
                core.cmd(m64run.CMD_STOP)

        lib.DebugSetCallbacks(on_init, on_update, on_vi)
        core.cmd(m64run.CMD_SET_FRAME_CALLBACK, 0, C.cast(on_frame, C.c_void_p))
        core.cmd(m64run.CMD_EXECUTE)
        print("codetreeprobe: %d completed calls in %d rendered frames" % (st["calls"], st["frame"]))


if __name__ == "__main__":
    main()
