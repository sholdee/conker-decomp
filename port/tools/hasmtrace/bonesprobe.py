#!/usr/bin/env python3
"""Measures where the frame data of anim_buildBoneMatrices points when the loader did not refresh it.

    python3 /hasmtrace/bonesprobe.py ROM LOGIC_FRAMES EMUMODE

It runs as divprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, the working directory /opt/m64p, EMUMODE 0 or 1. It runs the attract mode with no input and stops after
LOGIC_FRAMES logic frames. `actor_loadAnimFrames` skips a channel whose frame size (`header[i][5]`) is 0 or whose
`frameRom[i]` is 0, so `AnimInstance.frameBuf[i]` keeps the address that an earlier call stored: an address in the
`frameBuf` array of an earlier `actor_computeBones` (sp + 152, 0x320 bytes, in a frame of 1056 bytes). Breakpoints:

- 0x15018884 and the returns 0x15018720 and 0x15018730 of `game_processMessage`: the logic frame, counted as
  fetchprobe.py counts it (the index of the next STATE record).
- 0x150A81D0, the entry of `anim_buildBoneMatrices`. $sp is the caller's: for the caller `actor_computeBones`
  ($ra 0x1502DE20) its `frameBuf` is at sp + 152. For each call with an AnimInstance ($a2) and a channel that the
  loader skipped (channel 0, and channel 1 when the blend timer is above 0), it logs `frameBuf[i]`, $sp, where the
  pointer lies (in this call's `frameBuf`, or elsewhere), the $sp of the call that last stored a fresh pointer for
  this channel, and the 16 bytes at the pointer. It counts the bits that the decode of that channel takes from the
  frame data: the root nibbles (`header[6]`, `header[7] & 0xF`), the nibble of each angle and scale descriptor, and
  6 bytes for each set bit of the translation mask (header flag 0x80). With 0 bits, the 8-byte loads of the bit
  buffers are dead: their value reaches no result. It prints the first 8 calls of each place of the pointer.

It changes no game code and no state.
"""
import ctypes as C
import os
import sys
import tempfile

ENTRY, RA_BONES, LOGIC = 0x150A81D0, 0x1502DE20, 0x15018884
SYNC = (0x15018720, 0x15018730)
POINTS = (ENTRY, LOGIC) + SYNC
FRAMEBUF_SP, FRAMEBUF_SIZE = 152, 0x320


def main():
    rom, logic_frames, emumode = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    sys.path.insert(0, "/dyntrace")
    import m64run

    out = tempfile.mkdtemp(prefix="bonesprobe-")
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
    st = {"frame": 0, "logic": 0, "records": 0, "in_pass": False, "regs": None, "ram": None, "calls": 0,
          "skipped": 0, "skipped_null": 0, "fresh": {}, "where": {}, "bits": {}, "logged": {}, "rom0": 0}

    def word(a):
        return st["ram"][(a & 0x7FFFFF) >> 2]

    def byte(a):
        return (word(a & ~3) >> (8 * (3 - (a & 3)))) & 0xFF

    def bits_taken(h):
        """The bits that a decode of header h takes from the frame data (bonemtxeval.s, as bonematrices.c)."""
        hb = [byte(h + k) for k in range(0x1D0)]
        n = (hb[6] >> 4) + (hb[6] & 0xF) + (hb[7] & 0xF)
        q = 0xA + ((hb[7] & 0x40) >> 5) + ((hb[7] & 0x20) >> 4)
        nch = hb[1]
        if hb[7] & 0x80:
            mask = int.from_bytes(bytes(hb[q:q + 8]), "big")
            n += 48 * bin(mask >> (64 - min(nch - 1, 64))).count("1") if nch > 1 else 0
            q += ((nch - 1 + 15) >> 4) << 1
        for _ in range((nch - 1) * 3):
            s0 = hb[q] << 8 | hb[q + 1]
            n += s0 & 0xF
            if s0 & 0x10:
                n += hb[q + 3] & 0xF
                q += 4
            else:
                q += 2
        return n, hb[:0x18]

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
        if pc == LOGIC:
            st["logic"] += 1
            st["in_pass"] = True
        elif pc in SYNC:
            if st["in_pass"] and reg(2) != 0:
                st["records"] += 1
            st["in_pass"] = False
        elif pc == ENTRY and reg(6) != 0:
            st["calls"] += 1
            sp, anim, ra = reg(29), reg(6), reg(31)
            timer = (word(anim + 0x3C) >> 16) & 0xFFFF
            timer -= 0x10000 if timer & 0x8000 else 0
            for ch in range(2 if timer > 0 else 1):
                h = anim + 0x40 + 0x1D0 * ch
                ptr, rom, size = word(anim + 0x30 + 4 * ch), word(anim + 0x28 + 4 * ch), byte(h + 5)
                key = (anim, ch)
                if size != 0 and rom != 0:
                    st["fresh"][key] = (ptr, sp, st["records"])
                    continue
                st["rom0"] += rom == 0 and size != 0
                st["skipped"] += 1
                if ptr == 0:
                    st["skipped_null"] += 1
                    continue
                n, hb = bits_taken(h)
                st["bits"][n] = st["bits"].get(n, 0) + 1
                base = sp + FRAMEBUF_SP
                inside = ra == RA_BONES and base <= ptr < base + FRAMEBUF_SIZE
                where = "this call's frameBuf" if inside else "elsewhere"
                st["where"][where] = st["where"].get(where, 0) + 1
                st["logged"][where] = st["logged"].get(where, 0) + 1
                if st["logged"][where] <= 8:
                    old = st["fresh"].get(key, (0, 0, -1))
                    data = " ".join("%02x" % byte(ptr + k) for k in range(16))
                    print("bonesprobe: logic frame %d, anim %08X ch %d frameRom %08X size %d: frameBuf %08X, sp %08X "
                          "(frameBuf at %08X, ra %08X): %s; stored at sp %08X in logic frame %d; bits %d; "
                          "header %s; bytes %s" % (st["records"], anim, ch, rom, size, ptr, sp, base, ra, where,
                                                   old[1], old[2], n, " ".join("%02x" % b for b in hb), data),
                          flush=True)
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
    print("bonesprobe: %d video frames, %d passes of message 1, %d STATE records, %d calls with an AnimInstance" % (
        st["frame"], st["logic"], st["records"], st["calls"]))
    print("bonesprobe: %d channels skipped by the loader (%d with frameRom 0 and a frame size), %d with frameBuf "
          "NULL" % (st["skipped"], st["rom0"], st["skipped_null"]))
    print("bonesprobe: the others: where the pointer lies %s; bits taken %s" % (st["where"], st["bits"]))


if __name__ == "__main__":
    main()
