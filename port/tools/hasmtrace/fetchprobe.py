#!/usr/bin/env python3
"""Measures whether the bank loader's fetch finds a bank record in the attract run.

    python3 /hasmtrace/fetchprobe.py ROM LOGIC_FRAMES EMUMODE

It runs as divprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, the working directory /opt/m64p, EMUMODE 0 or 1. It stops after LOGIC_FRAMES logic frames.
`audio_fetchBank` (`audiomgr.c`, 0x10009CBC) is called through the pointer that `audio_bankFetchNew` returns.
Breakpoints:

- 0x15018884, the case of message 1 in `game_processMessage`: a pass of the main loop that runs a logic frame.
- 0x15018720 and 0x15018730, the returns of `game_processMessage` in `game_mainLoop`: the oracle's sync point.
  After a pass of message 1 that returns non-zero, the reference writes one STATE record there. The logic
  frame of an event is the index of the next STATE record, as the oracle and the port count it: the number of
  records before the event.
- 0x10009CBC, the entry of `audio_fetchBank`: the caller ($ra).
- 0x10009CF0, after `beqz` on bit 0 of `*slot`: the slot holds a ROM reference, so the fetch needs a record.
- 0x10009D1C, after `bnezl` on the free list: the free list is empty.
- 0x10009D60, `beqz $a2`: after the search of the loaded list. $a2 is the record to reuse. If it is 0, the fetch
  finds no record. Here a replay of the port stops with a message. In ordinary play the fetch returns NULL, as on
  the N64, and the game tries again later (port/src/audio/bankrecord.c).

It changes no game code and no state.
"""
import ctypes as C
import os
import sys
import tempfile

LOGIC, ENTRY, NEED, EMPTY, CHOOSE = 0x15018884, 0x10009CBC, 0x10009CF0, 0x10009D1C, 0x10009D60
SYNC = (0x15018720, 0x15018730)
POINTS = (LOGIC, ENTRY, NEED, EMPTY, CHOOSE) + SYNC
CPU_REG = 2


def count(d, k):
    d[k] = d.get(k, 0) + 1


def main():
    rom, logic_frames, emumode = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    sys.path.insert(0, "/dyntrace")
    import m64run

    out = tempfile.mkdtemp(prefix="fetchprobe-")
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
    st = {"frame": 0, "logic": 0, "records": 0, "in_pass": False, "in_pass_fetches": 0, "regs": None, "calls": 0, "callers": {}, "need": 0, "need_frames": {},
          "empty": 0, "empty_frames": {}, "reused": 0, "none": 0, "none_frames": {}}

    @C.CFUNCTYPE(None)
    def on_init():
        lib.DebugSetRunState(2)
        for a in POINTS:
            lib.DebugBreakpointCommand(2, 0, C.byref(Bkp(a, a, 0x09)))

    @C.CFUNCTYPE(None, C.c_uint)
    def on_update(pc):
        if st["regs"] is None:
            st["regs"] = (C.c_int64 * 32).from_address(lib.DebugGetCPUDataPtr(CPU_REG))
        r = st["regs"]
        reg = lambda i: r[i] & 0xFFFFFFFF  # noqa: E731
        frame = st["records"]
        if pc == LOGIC:
            st["logic"] += 1
            st["in_pass"] = True
        elif pc in SYNC:
            if st["in_pass"] and reg(2) != 0:
                st["records"] += 1
            st["in_pass"] = False
        elif pc == ENTRY:
            st["calls"] += 1
            count(st["callers"], reg(31))
        elif pc == NEED:
            st["need"] += 1
            st["in_pass_fetches"] += st["in_pass"]
            count(st["need_frames"], frame)
        elif pc == EMPTY:
            st["empty"] += 1
            count(st["empty_frames"], frame)
        elif pc == CHOOSE:
            if reg(6) == 0:
                st["none"] += 1
                count(st["none_frames"], frame)
            else:
                st["reused"] += 1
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
        if st["logic"] >= logic_frames:
            core.cmd(m64run.CMD_STOP)

    core.cmd(m64run.CMD_SET_FRAME_CALLBACK, 0, C.cast(on_frame, C.c_void_p))
    core.cmd(m64run.CMD_EXECUTE)
    h = lambda d: {("%08X" % k if k > 0xFFFF else k): v for k, v in sorted(d.items())}  # noqa: E731
    print("fetchprobe: %d video frames, %d passes of message 1, %d STATE records, %d calls; callers %s" % (
        st["frame"], st["logic"], st["records"], st["calls"], h(st["callers"])))
    print("fetchprobe: %d calls need a record (%d during a pass of message 1), in logic frames %s" % (
        st["need"], st["in_pass_fetches"], h(st["need_frames"])))
    print("fetchprobe: free list empty %d, in logic frames %s" % (st["empty"], h(st["empty_frames"])))
    print("fetchprobe: a loaded record reused %d; no record %d, in logic frames %s" % (
        st["reused"], st["none"], h(st["none_frames"])))


if __name__ == "__main__":
    main()
