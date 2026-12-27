#!/usr/bin/env python3
"""Measures the byte that text_parseFormat reads after the format "#" of an icon.

    python3 /hasmtrace/iconprobe.py OUT -- ORARUN_ARGS...

It runs as replayprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, port/oracle at /oracle, tools/dyntrace at /dyntrace and the other mounts of port/oracle/record.sh, with
--emumode 0 or 1. A normal boot with a route (--route) goes through the file menu.

In the "#" branch, text_parseFormat adds 2 to `format` (0x15043100, `addiu $s2, $s2, 2`). Each icon format in the
game is the literal "#", 2 bytes, so `format` then points past the string. The branch does not end the line, so the
loop loads `*format` again (0x15043154, `lbu $v1, 0($s2)`), and the outer loop loads it once more. The breakpoint is
0x15043104, after the addition. OUT gets one line for each hit: the logic frame (as replayprobe.py counts it), the
caller of text_parseFormat (the saved $ra at sp+68), `format` - 2, the two bytes of the string and the byte at
`format`, which the loop reads. The probe changes no game code and no state.
"""
import ctypes as C
import os
import sys
import tempfile

STATES = 0x80400210  # ORC(0x10): the STATE records written so far
AFTER_SKIP = 0x15043104  # text_parseFormat, the instruction after `addiu $s2, $s2, 2` of the "#" branch
CPU_REG = 2


def main():
    split = sys.argv.index("--")
    outfile = sys.argv[1]
    sys.argv = ["orarun.py"] + sys.argv[split + 1:]
    sys.path.insert(0, "/oracle")
    sys.path.insert(0, "/dyntrace")
    import orarun

    libdir = tempfile.mkdtemp(prefix="iconprobe-")  # the core with the debugger, as orarun.Core loads it
    os.symlink("/opt/m64p/libmupen64plus-dbg.so.2", os.path.join(libdir, "libmupen64plus.so.2"))
    st = {"regs": None, "ram": None, "rows": [], "values": {}}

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
            lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(AFTER_SKIP, AFTER_SKIP, 0x09)))

        @C.CFUNCTYPE(None, C.c_uint)
        def on_update(pc):
            if st["regs"] is None:
                st["regs"] = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(CPU_REG))
                st["ram"] = core.rdram()
            r = st["regs"]
            fmt = r[18] & 0xFFFFFFFF
            sp = r[29] & 0xFFFFFFFF
            frame = word(STATES)
            read = byte(fmt)
            st["values"][read] = st["values"].get(read, 0) + 1
            st["rows"].append("%d %08X %08X %02X %02X %02X" % (frame, word(sp + 68), fmt - 2, byte(fmt - 2),
                                                               byte(fmt - 1), read))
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
            f.write("# logic frame, caller, string, its two bytes, the byte read after it\n")
            f.write("".join(row + "\n" for row in st["rows"]))
        print("iconprobe: %d hits; the byte read after the string: %s" % (
            len(st["rows"]), ", ".join("0x%02X in %d" % kv for kv in sorted(st["values"].items()))))


if __name__ == "__main__":
    main()
