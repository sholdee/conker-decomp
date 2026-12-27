#!/usr/bin/env python3
"""Measures the bytes that a game copy reads past its source object.

    python3 /hasmtrace/copyprobe.py OUT ADDR:RA:REG:OFF:LEN[,...] -- ORARUN_ARGS...

It runs as replayprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, port/oracle at /oracle, tools/dyntrace at /dyntrace and the other mounts of port/oracle/record.sh, with
--emumode 0 or 1. Each spec is a breakpoint, in hexadecimal: ADDR is the instruction, RA the offset from $sp of the
saved $ra of the function (the caller), REG the register (decimal) and OFF the offset of the first byte to read, and
LEN the number of bytes. OUT gets one line for each hit: the logic frame (as replayprobe.py counts it), ADDR, the
caller, $REG + OFF and the bytes. The probe changes no game code and no state.

The two first uses (December 8, 2026):
- 151BEAC4:34:29:54:18, the `jal memcpy` of effect_spawnStatPickup, which copies 0x18 bytes from `extra` at sp+0x54.
  `extra` (StatPickupData) is 0x14 bytes; the last 4 bytes come from sp+0x68.
- 15140850:2c:5:5c:20, the `jal memcpy` of flare_spawnGlow, which copies a2 bytes from a1. A caller that gives a
  GlowShape (0x5C bytes) and 0x7C copies the 0x20 bytes after it.
"""
import ctypes as C
import os
import sys
import tempfile

STATES = 0x80400210  # ORC(0x10): the STATE records written so far
CPU_REG = 2


def main():
    split = sys.argv.index("--")
    outfile = sys.argv[1]
    specs = {}
    for spec in sys.argv[2].split(","):
        addr, ra, reg, off, length = (int(v, 16) for v in spec.split(":"))
        specs[addr] = (ra, int(spec.split(":")[2], 10), off, length)
    sys.argv = ["orarun.py"] + sys.argv[split + 1:]
    sys.path.insert(0, "/oracle")
    sys.path.insert(0, "/dyntrace")
    import orarun

    libdir = tempfile.mkdtemp(prefix="copyprobe-")  # the core with the debugger, as orarun.Core loads it
    os.symlink("/opt/m64p/libmupen64plus-dbg.so.2", os.path.join(libdir, "libmupen64plus.so.2"))
    st = {"regs": None, "ram": None, "rows": []}

    class Bkp(C.Structure):
        _fields_ = [("address", C.c_uint32), ("endaddr", C.c_uint32), ("flags", C.c_uint)]

    def word(a):
        return st["ram"][(a & 0x7FFFFF) >> 2]

    def byte(a):
        return (word(a & ~3) >> (8 * (3 - (a & 3)))) & 0xFF

    base_init = orarun.Core.__init__

    def init(core, m64p, cfgdir, datadir):
        base_init(core, libdir, cfgdir, datadir)
        lib = core.lib
        lib.DebugGetCPUDataPtr.restype = C.c_void_p
        lib.DebugBreakpointCommand.restype = C.c_int
        core.set("Core", "EnableDebugger", True)

        @C.CFUNCTYPE(None)
        def on_init():
            lib.DebugSetRunState(2)
            for a in specs:
                lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(a, a, 0x09)))

        @C.CFUNCTYPE(None, C.c_uint)
        def on_update(pc):
            if st["regs"] is None:
                st["regs"] = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(CPU_REG))
                st["ram"] = core.rdram()
            r = st["regs"]
            if pc in specs:
                ra, reg, off, length = specs[pc]
                sp = r[29] & 0xFFFFFFFF
                base = ((r[reg] & 0xFFFFFFFF) + off) & 0xFFFFFFFF
                data = "".join("%02X" % byte(base + i) for i in range(length))
                st["rows"].append("%d %08X %08X %08X %s" % (word(STATES), pc, word(sp + ra), base, data))
            lib.DebugSetRunState(2)
            lib.DebugStep()

        @C.CFUNCTYPE(None)
        def on_vi():
            pass

        core.probe_callbacks = (on_init, on_update, on_vi)  # kept alive for the whole run
        lib.DebugSetCallbacks(on_init, on_update, on_vi)

    orarun.Core.__init__ = init
    try:
        orarun.main()
    finally:
        with open(outfile, "w") as f:
            f.write("# logic frame, breakpoint, caller, first byte read, bytes\n")
            f.write("".join(row + "\n" for row in st["rows"]))
        print("copyprobe: %d hits" % len(st["rows"]))


if __name__ == "__main__":
    main()
