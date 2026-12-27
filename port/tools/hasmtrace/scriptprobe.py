#!/usr/bin/env python3
"""Measures the paths and the register hazards of script_runTask (ScriptInterp/scriptinterp.s) and script_exitTask
(TaskExit/taskexit.s) in the attract run.

    python3 /hasmtrace/scriptprobe.py ROM FRAMES EMUMODE

It runs as divprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, the working directory /opt/m64p, EMUMODE 0 or 1. Breakpoints:

- 0x150ADAF0, the entry: the caller, the entry point ($a1), and whether another run of the interpreter is active.
- 0x150ADBC4, the fetch of each instruction: the opcode, the long-immediate bit, the mode of each operand that the
  instruction reads (gScriptOperandSlots), and the depth of the script stack ($s5). It counts the uses that read a
  stale register: mode 5 as operand 1 of an opcode that reads operand 1 as a value, and mode 2 as operand 3.
- The divisions (`div` of opcodes 4 and 5, `divu` of builtin 7, `ddiv` of builtin 12): a divisor of 0, -2^31 / -1.
- The `add`, `sub` and `neg` of opcodes 1, 2 and 6, of `enter` (opcode 27) and of builtins 9 and 10: a signed
  overflow, which traps on the N64.
- 0x150ADFFC, the `jalr` of a builtin: its number. 0x150AE140: the handler table and the class of a command.
- 0x150AE280, script_exitTask: gScriptSavedSp against the frame of the innermost active run.
- 0x150AE0AC, the shared epilogue: whether $sp is the frame of the innermost active run.

It changes no game code and no state.
"""
import ctypes as C
import os
import sys
import tempfile

ENTRY, FETCH, EPILOGUE, EXITTASK = 0x150ADAF0, 0x150ADBC4, 0x150AE0AC, 0x150AE280
BUILTIN, HANDLER = 0x150ADFFC, 0x150AE140
DIVS = {0x150ADE4C: (11, 12, "div"), 0x150ADE5C: (11, 12, "mod"), 0x150AE1A0: (2, 10, "random"),
        0x150AE1E8: (10, 11, "fixDiv")}
ADDS = {0x150ADE24: (11, 12, "+", "add"), 0x150ADE30: (11, 12, "-", "sub"), 0x150ADE6C: (0, 11, "-", "neg"),
        0x150AE04C: (21, 10, "-", "enter"), 0x150AE204: (10, 12, "+", "countUp"),
        0x150AE244: (10, 12, "-", "countDown")}
POINTS = (ENTRY, FETCH, EPILOGUE, EXITTASK, BUILTIN, HANDLER) + tuple(DIVS) + tuple(ADDS)
TABLES = {0x80088420: "start", 0x8008845C: "end", 0x80088498: "query", 0x800884D4: "command"}
SAVED_SP, STACK, OPERAND_SLOTS = 0x800D3858, 0x800D3860, 0x80087358
READS_OPERAND1 = {15, 16, 17, 24, 25, 26, 27, 30}  # the handlers that read the value of operand 1 ($t2)
CPU_REG = 2


def count(d, k):
    d[k] = d.get(k, 0) + 1


def s32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v & 0x80000000 else v


def main():
    rom, frames, emumode = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    sys.path.insert(0, "/dyntrace")
    import m64run

    out = tempfile.mkdtemp(prefix="scriptprobe-")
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
    st = {"frame": 0, "regs": None, "ram": None, "calls": 0, "callers": {}, "entries": {}, "nested": 0,
          "active": [], "first": None, "insns": 0, "ops": {}, "long": 0, "modes": {}, "stale1": {}, "stale3": {},
          "pushdata": 0, "immdest": {}, "badop": 0, "minsp": STACK + 0x17FC, "divs": {}, "div0": {}, "divovf": 0,
          "adds": {}, "ovf": {}, "builtins": {}, "handlers": {}, "exits": 0, "exit_bad": 0, "exit_nested": 0,
          "epi_ok": 0, "epi_bad": 0, "returned_inner": False}

    def word(a):
        return st["ram"][(a & 0x7FFFFF) >> 2]

    def half(a):
        w = word(a & ~3)
        return (w & 0xFFFF) if a & 2 else (w >> 16)

    def byte(a):
        return (word(a & ~3) >> (8 * (3 - (a & 3)))) & 0xFF

    @C.CFUNCTYPE(None)
    def on_init():
        lib.DebugSetRunState(2)
        for a in POINTS:
            lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(a, a, 0x09)))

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
            count(st["entries"], reg(5))
            if st["active"]:
                st["nested"] += 1
            st["active"].append((reg(29) - 0x48) & 0xFFFFFFFF)
            if st["first"] is None:
                st["first"] = "frame %d: ra %08X task %08X entry %d" % (st["frame"], reg(31), reg(4), reg(5))
        elif pc == FETCH:
            st["insns"] += 1
            w = half(reg(17))
            op, slots = w & 0x3F, byte(OPERAND_SLOTS + (w & 0x3F))
            count(st["ops"], op)
            if op == 0 or op > 30:
                st["badop"] += 1
            st["long"] += (w >> 6) & 1 if slots > 1 else 0
            modes = [(w >> 13) & 7, (w >> 10) & 7, (w >> 7) & 7][:max(0, (slots if slots else 4) - 1)]
            for k, m in enumerate(modes):
                count(st["modes"], "%d:%d" % (k + 1, m))
            if modes and modes[0] == 5 and op in READS_OPERAND1:
                count(st["stale1"], op)
            if len(modes) == 3 and modes[2] == 2:
                count(st["stale3"], op)
            if modes and op == 24 and modes[0] == 2:
                st["pushdata"] += 1
            if modes and modes[0] in (3, 4, 6) and op not in READS_OPERAND1 and op != 28:
                count(st["immdest"], op)
            st["minsp"] = min(st["minsp"], reg(21))
        elif pc in DIVS:
            n, d, name = DIVS[pc]
            count(st["divs"], name)
            if reg(d) == 0:
                count(st["div0"], name)
            if name != "random" and reg(d) == 0xFFFFFFFF and reg(n) == 0x80000000:
                st["divovf"] += 1
        elif pc in ADDS:
            a, b, sign, name = ADDS[pc]
            count(st["adds"], name)
            x = s32(reg(a)) if a else 0
            v = x + s32(reg(b)) if sign == "+" else x - s32(reg(b))
            if not -2**31 <= v < 2**31:
                count(st["ovf"], name)
        elif pc == BUILTIN:
            count(st["builtins"], reg(10) >> 2)
        elif pc == HANDLER:
            count(st["handlers"], "%s %d" % (TABLES.get(reg(3), "%08X" % reg(3)), (word(reg(4)) >> 12) & 0xF))
        elif pc == EXITTASK:
            st["exits"] += 1
            if not st["active"] or word(SAVED_SP) != st["active"][-1]:
                st["exit_bad"] += 1
            if len(st["active"]) > 1:
                st["exit_nested"] += 1
        elif pc == EPILOGUE:
            if st["active"] and reg(29) == st["active"][-1]:
                st["epi_ok"] += 1
                st["active"].pop()
            else:
                st["epi_bad"] += 1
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
    print("scriptprobe: %d frames, %d calls, first %s" % (st["frame"], st["calls"], st["first"]))
    print("scriptprobe: callers %s; entry points %s; nested calls %d" % (h(st["callers"]), h(st["entries"]),
                                                                       st["nested"]))
    print("scriptprobe: %d instructions; opcodes %s; opcode 0 or above 30: %d; long immediates %d" % (
        st["insns"], h(st["ops"]), st["badop"], st["long"]))
    print("scriptprobe: operand modes %s" % h(st["modes"]))
    print("scriptprobe: stale reads: mode 5 as operand 1 %s, mode 2 as operand 3 %s; push of a data address %d" % (
        st["stale1"], st["stale3"], st["pushdata"]))
    print("scriptprobe: an immediate as the destination %s; lowest script stack pointer %08X (stack %08X)" % (
        st["immdest"], st["minsp"], STACK))
    print("scriptprobe: divisions %s; by zero %s; -2^31 / -1 %d" % (st["divs"], st["div0"], st["divovf"]))
    print("scriptprobe: add and sub %s; overflow %s" % (st["adds"], st["ovf"]))
    print("scriptprobe: builtins %s; handlers %s" % (h(st["builtins"]), h(st["handlers"])))
    print("scriptprobe: script_exitTask %d, gScriptSavedSp not the innermost frame %d, with a nested run active %d" % (
        st["exits"], st["exit_bad"], st["exit_nested"]))
    print("scriptprobe: epilogue with $sp at the innermost frame %d, other %d; still active at the end %d" % (
        st["epi_ok"], st["epi_bad"], len(st["active"])))


if __name__ == "__main__":
    main()
