#!/usr/bin/env python3
"""Measures the register hazards and the inputs of the routines of mp3huffman.s, mp3imdctlong.s and mp3imdctshort.s
(Audio/Mp3Decoder) in the attract run.

    python3 /hasmtrace/mp3probe.py ROM FRAMES EMUMODE

It runs as divprobe.py runs (its docstring): the conker-emu-hasmtrace image, port/tools/hasmtrace mounted at
/hasmtrace, the working directory /opt/m64p, EMUMODE 0 or 1. Breakpoints (US addresses):

- 0x151F8960, mp3_getBits: the caller, n, the bit position, and the first 64 calls with their results (at the
  `jr $ra`, 0x151F898C), so that the port's results can be compared with them.
- 0x151F8994 and 0x151F8B4C, mp3_decodeBigValues and mp3_decodeCount1: table, line, linbits and end; $s0 to $s7,
  $fp and $gp at the entry and at the return (0x151F8B44, 0x151F8CE8); the return value.
- 0x151F8870, mp3_decodeHuffCode: the caller, and whether $a2, $s0 and $s5 hold the table, its tree root
  (gMp3HuffTreeRoots[table]) and gMp3HuffLookup. 0x151F88B0 and 0x151F88D4: the lookup path or the tree walk.
  0x151F8924: x and y of a leaf.
- 0x151F892C, mp3_getBitsReg: the caller and n ($s1).
- 0x151F8CF0 and 0x151F9BF0, mp3_imdctLong and mp3_imdctShort: the caller, sb, the window (the fifth argument of
  mp3_imdctLong, at sp + 0x10), $gp, whether the arrays (xr, out and overlap of 18 floats, the window of 36) overlap,
  and the classes of their input words (NaN, infinity, denormal, -0.0). At the `jr $ra` (0x151F9BE0, 0x151FA11C):
  $sp, $s0 to $s7, $fp and $gp as at the entry. An entry with no return since the last entry is counted apart: with the
  same $sp and $ra it is the same call again, and it is not counted as a call. For the first 16 calls of mp3_imdctLong, the CRC32 of the input words
  and of the output words (xr, out and overlap, big-endian), so that the port's results can be compared with them.

It changes no game code and no state.
"""
import ctypes as C
import os
import sys
import tempfile
import zlib

GETBITS, GETBITS_RET = 0x151F8960, 0x151F898C
BIG, BIG_RET, C1, C1_RET = 0x151F8994, 0x151F8B44, 0x151F8B4C, 0x151F8CE8
HUFF, HUFF_FAST, HUFF_TREE, HUFF_LEAF, GBR = 0x151F8870, 0x151F88B0, 0x151F88D4, 0x151F8924, 0x151F892C
ROOTS, LOOKUP = 0x800E0E20, 0x800E0E24  # gMp3HuffTreeRoots, gMp3HuffLookup (the %hi/%lo of the routines)
LONG, LONG_RET, SHORT, SHORT_RET = 0x151F8CF0, 0x151F9BE0, 0x151F9BF0, 0x151FA11C
POINTS = (GETBITS, GETBITS_RET, BIG, BIG_RET, C1, C1_RET, HUFF, HUFF_FAST, HUFF_TREE, HUFF_LEAF, GBR, LONG, LONG_RET,
          SHORT, SHORT_RET)
SAVED = (16, 17, 18, 19, 20, 21, 22, 23, 28, 30)
CPU_REG = 2


def fclass(w):
    e, m = (w >> 23) & 0xFF, w & 0x7FFFFF
    if e == 0xFF:
        return "nan" if m else "inf"
    if e == 0 and m:
        return "denormal"
    return "-0.0" if w == 0x80000000 else None


def count(d, k):
    d[k] = d.get(k, 0) + 1


def s32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v & 0x80000000 else v


def main():
    rom, frames, emumode = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    sys.path.insert(0, "/dyntrace")
    import m64run

    out = tempfile.mkdtemp(prefix="mp3probe-")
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
    st = {"frame": 0, "regs": None, "ram": None, "gb": 0, "gb_callers": {}, "gb_n": {}, "gb_maxbit": 0,
          "gb_first": [], "gb_cur": None, "gb_firstframe": None, "big": 0, "c1": 0, "tables": {}, "linbits": {},
          "big_span": {}, "c1_line": {}, "c1_span_neg": 0, "saved": None, "saved_ok": 0, "saved_bad": 0,
          "ret": {}, "table": None, "huff": 0, "huff_callers": {}, "huff_regs_ok": 0, "huff_regs_bad": 0,
          "fast": 0, "tree": 0, "leaf_neg": 0, "leaf_max": 0, "gbr_callers": {}, "gbr_n": {},
          "imdct": {"long": {}, "short": {}}, "imdct_entry": None, "imdct_first": [], "imdct_cur": None, "imdct_open": None}

    def word(a):
        return st["ram"][(a & 0x7FFFFF) >> 2]

    def byte(a):
        return (word(a & ~3) >> (24 - 8 * (a & 3))) & 0xFF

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
        if pc == GETBITS:
            st["gb"] += 1
            if st["gb_firstframe"] is None:
                st["gb_firstframe"] = st["frame"]
            count(st["gb_callers"], reg(31))
            n, bit = s32(reg(6)), s32(word(reg(5)))
            count(st["gb_n"], n)
            st["gb_maxbit"] = max(st["gb_maxbit"], bit)
            a = reg(4) + ((bit & 0xFFFFFFFF) >> 3)
            st["gb_cur"] = (st["frame"], bit, n, "".join("%02X" % byte(a + i) for i in range(4)))
        elif pc == GETBITS_RET:
            if len(st["gb_first"]) < 64:
                st["gb_first"].append(st["gb_cur"] + (reg(2),))
        elif pc in (BIG, C1):
            st["big" if pc == BIG else "c1"] += 1
            table, line, bit = s32(reg(6)), s32(reg(7)), s32(word(reg(5)))
            st["table"] = table
            count(st["tables"], table)
            st["saved"] = tuple(reg(i) for i in SAVED)
            if pc == BIG:
                linbits, end = s32(word(reg(29) + 0x10)), s32(word(reg(29) + 0x14))
                count(st["linbits"], linbits)
                count(st["big_span"], "<=0" if end - line <= 0 else ("odd" if (end - line) & 1 else "even"))
            else:
                end = s32(word(reg(29) + 0x10))
                count(st["c1_line"], ">=576" if line >= 576 else "<576")
                st["c1_span_neg"] += end - bit <= 0
        elif pc in (BIG_RET, C1_RET):
            if tuple(reg(i) for i in SAVED) == st["saved"]:
                st["saved_ok"] += 1
            else:
                st["saved_bad"] += 1
            count(st["ret"], ("big " if pc == BIG_RET else "count1 ") + str(min(s32(reg(2)), 999)))
        elif pc == HUFF:
            st["huff"] += 1
            count(st["huff_callers"], reg(31))
            t = st["table"]
            ok = t is not None and s32(reg(6)) == t and reg(16) == word(word(ROOTS) + 4 * t) and reg(21) == word(LOOKUP)
            st["huff_regs_ok" if ok else "huff_regs_bad"] += 1
        elif pc == HUFF_FAST:
            st["fast"] += 1
        elif pc == HUFF_TREE:
            st["tree"] += 1
        elif pc == HUFF_LEAF:
            x = s32(reg(2))
            st["leaf_neg"] += x < 0
            st["leaf_max"] = max(st["leaf_max"], x)
        elif pc == GBR:
            count(st["gbr_callers"], reg(31))
            count(st["gbr_n"], s32(reg(17)))
        elif pc in (LONG, SHORT):
            d = st["imdct"]["long" if pc == LONG else "short"]
            if st["imdct_open"] is not None:  # an entry with no return since the last one
                same = st["imdct_open"] == (pc, reg(29), reg(31))
                count(d, "entry again with the same $sp and $ra" if same else "entry while another call is open")
                if same:
                    lib.DebugSetRunState(2)
                    lib.DebugStep()
                    return
            st["imdct_open"] = (pc, reg(29), reg(31))
            count(d, "calls")
            count(d, "caller %08X" % reg(31))
            count(d, "sb odd" if reg(5) & 1 else "sb even")
            count(d, "sb %s" % ("<32" if reg(5) < 32 else ">=32"))
            count(d, "gp %08X" % reg(28))
            arrays = [("xr", reg(4), 18), ("out", reg(6), 18), ("overlap", reg(7), 18)]
            if pc == LONG:
                arrays.append(("window", word(reg(29) + 0x10), 36))
                count(d, "window %08X" % arrays[3][1])
            for i, (na, a, n) in enumerate(arrays):
                for nb, b, m in arrays[i + 1:]:
                    if a < b + 4 * m and b < a + 4 * n:
                        count(d, "overlap of %s and %s" % (na, nb))
                if na != "out":
                    for k in range(n):
                        c = fclass(word(a + 4 * k))
                        if c:
                            count(d, "%s %s" % (na, c))
            st["imdct_entry"] = (reg(29),) + tuple(reg(i) for i in SAVED)
            if pc == LONG and len(st["imdct_first"]) < 16:
                ws = lambda a, n: b"".join(word(a + 4 * k).to_bytes(4, "big") for k in range(n))  # noqa: E731
                st["imdct_cur"] = [st["frame"], reg(5) & 0xFFFFFFFF, [(a, n) for _, a, n in arrays],
                                   "%08X" % zlib.crc32(b"".join(ws(a, n) for na, a, n in arrays if na != "out"))]
            else:
                st["imdct_cur"] = None
        elif pc in (LONG_RET, SHORT_RET):
            d = st["imdct"]["long" if pc == LONG_RET else "short"]
            st["imdct_open"] = None
            same =(reg(29),) + tuple(reg(i) for i in SAVED) == st["imdct_entry"]
            count(d, "$sp and saved registers at the return: " + ("equal" if same else "changed"))
            cur = st["imdct_cur"]
            if pc == LONG_RET and cur is not None:
                ws = lambda a, n: b"".join(word(a + 4 * k).to_bytes(4, "big") for k in range(n))  # noqa: E731
                xr, out, ov = cur[2][:3]
                st["imdct_first"].append(cur[:2] + [cur[3], "%08X" % zlib.crc32(ws(*xr) + ws(*out) + ws(*ov))])
                st["imdct_cur"] = None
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
    print("mp3probe: %d frames; mp3_getBits: %d calls from frame %s, callers %s" % (
        st["frame"], st["gb"], st["gb_firstframe"], h(st["gb_callers"])))
    print("mp3probe: mp3_getBits n %s; largest bit position %d" % (h(st["gb_n"]), st["gb_maxbit"]))
    for f, bit, n, b, v in st["gb_first"]:
        print("mp3probe: getBits frame %d bit %d n %d bytes %s -> %08X" % (f, bit, n, b, v))
    print("mp3probe: decodeBigValues %d, decodeCount1 %d; tables %s; linbits %s; end - line %s; count1 line %s, "
          "end <= bit %d" % (st["big"], st["c1"], h(st["tables"]), h(st["linbits"]), st["big_span"], st["c1_line"],
                              st["c1_span_neg"]))
    print("mp3probe: $s0-$s7, $fp, $gp at the return: equal %d, changed %d; returns %s" % (
        st["saved_ok"], st["saved_bad"], st["ret"]))
    print("mp3probe: decodeHuffCode %d calls, callers %s; $a2, $s0, $s5 as the caller set them %d, not %d" % (
        st["huff"], h(st["huff_callers"]), st["huff_regs_ok"], st["huff_regs_bad"]))
    print("mp3probe: lookup path %d, tree walk %d; leaves with x < 0: %d, largest x %d" % (
        st["fast"], st["tree"], st["leaf_neg"], st["leaf_max"]))
    print("mp3probe: getBitsReg callers %s, n %s" % (h(st["gbr_callers"]), h(st["gbr_n"])))
    for name in ("long", "short"):
        print("mp3probe: imdct%s %s" % (name, sorted(st["imdct"][name].items())))
    for f, sb, cin, cout in st["imdct_first"]:
        print("mp3probe: imdctLong frame %d sb %d in %s out %s" % (f, sb, cin, cout))


if __name__ == "__main__":
    main()
