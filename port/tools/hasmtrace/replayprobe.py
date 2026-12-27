#!/usr/bin/env python3
"""Runs the oracle's emulator front end (port/oracle/orarun.py) with breakpoints, and logs each hit with its logic
frame. A use: compare the calls of a game function in the reference with the port's, under one replay.

    python3 /hasmtrace/replayprobe.py OUT ADDR[,ADDR...] -- ORARUN_ARGS...

It runs in the conker-emu-hasmtrace image (port/tools/hasmtrace/hasmtrace.sh builds it), with
port/tools/hasmtrace mounted at /hasmtrace, port/oracle at /oracle, tools/dyntrace at /dyntrace and the other
mounts of port/oracle/record.sh. ORARUN_ARGS are the arguments that record.sh gives orarun.py, with --replay
for a replay. Breakpoints need an interpreter, so give --emumode 0 or 1. A replay gives the recorded input
whatever the timing, and its records can be compared with the recording (dump.py --replay-check).

OUT gets one line for each hit: the logic frame, the address and $a0 to $a3, in hexadecimal. The logic frame is
the trace code's count of STATE records so far (the word at 0x80400210, port/oracle/oracle.c, dyn_orSync). So a
hit in logic frame N comes before the STATE record with index N, as in the port. The probe changes no game code
and no state.
"""
import ctypes as C
import os
import sys
import tempfile

STATES = 0x80400210  # ORC(0x10): the STATE records written so far
CPU_REG = 2


def main():
    split = sys.argv.index("--")
    outfile, addrs = sys.argv[1], [int(a, 16) for a in sys.argv[2].split(",")]
    sys.argv = ["orarun.py"] + sys.argv[split + 1:]
    sys.path.insert(0, "/oracle")
    sys.path.insert(0, "/dyntrace")
    import orarun

    libdir = tempfile.mkdtemp(prefix="replayprobe-")  # the core with the debugger, as orarun.Core loads it
    os.symlink("/opt/m64p/libmupen64plus-dbg.so.2", os.path.join(libdir, "libmupen64plus.so.2"))
    st = {"regs": None, "ram": None, "rows": []}

    class Bkp(C.Structure):
        _fields_ = [("address", C.c_uint32), ("endaddr", C.c_uint32), ("flags", C.c_uint)]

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
            for a in addrs:
                lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(a, a, 0x09)))

        @C.CFUNCTYPE(None, C.c_uint)
        def on_update(pc):
            if st["regs"] is None:
                st["regs"] = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(CPU_REG))
                st["ram"] = core.rdram()
            r = st["regs"]
            frame = st["ram"][(STATES & 0x7FFFFF) >> 2]
            st["rows"].append("%d %08X %s" % (frame, pc, " ".join("%08X" % (r[i] & 0xFFFFFFFF) for i in (4, 5, 6, 7))))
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
            f.write("# logic frame, address, a0, a1, a2, a3\n")
            f.write("".join(row + "\n" for row in st["rows"]))
        print("replayprobe: %d hits" % len(st["rows"]))


if __name__ == "__main__":
    main()
