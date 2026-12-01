#!/usr/bin/env python3
"""m64run.py: a small mupen64plus front end for tools/dyntrace (Python ctypes, no other packages).

It boots a ROM headless, runs it for a number of frames and then stops. On the way it can:
  - write 16-bit values into RDRAM at boot and on every vertical interrupt (core cheats; the warp mailbox),
  - save screenshots (PNG, by the core) and raw frames (PPM, for numeric comparison) at given frames,
  - copy a range of RDRAM to a file when it stops (the trace buffer of an instrumented build).

The mupen64plus 2.6.0 release core is built without the debugger: DebugSetCallbacks, breakpoints and
DebugMemRead32 return M64ERR_UNSUPPORTED. DebugMemGetPointer(RDRAM) works, so this script reads the
memory directly. `--probe` prints what the core supports and exits.

Usage (inside the dyntrace image, under xvfb-run):
  m64run.py ROM --frames N [--shots 600,1200] [--raw 600] [--out DIR] [--poke ADDR=VALUE ...]
            [--dump ADDR:LEN:FILE ...] [--emumode 2] [--m64p /opt/m64p]
Frames are rendered frames, as counted by the core's frame callback (the same frames as --testshots).
"""
import argparse
import ctypes as C
import os
import sys
import time

M64ERR = ["SUCCESS", "NOT_INIT", "ALREADY_INIT", "INCOMPATIBLE", "INPUT_ASSERT", "INPUT_INVALID",
          "INPUT_NOT_FOUND", "NO_MEMORY", "FILES", "INTERNAL", "INVALID_STATE", "PLUGIN_FAIL",
          "SYSTEM_FAIL", "UNSUPPORTED", "WRONG_TYPE"]
CMD_ROM_OPEN, CMD_ROM_CLOSE, CMD_EXECUTE, CMD_STOP = 1, 2, 5, 6
CMD_SET_FRAME_CALLBACK, CMD_TAKE_NEXT_SCREENSHOT, CMD_CORE_STATE_SET, CMD_READ_SCREEN = 15, 16, 17, 18
CORE_SPEED_LIMITER = 5
PLUGIN_RSP, PLUGIN_GFX, PLUGIN_INPUT = 1, 2, 4
CMD_SEND_SDL_KEYDOWN, CMD_SEND_SDL_KEYUP = 13, 14
# controller 1 is the input-sdl plugin on the keyboard; nobody types, the script sends the key events.
# Each button is a letter key: its SDL 1.2 key number goes into the plugin's config, and its SDL2 scancode
# is what M64CMD_SEND_SDL_KEYDOWN takes. The keys avoid the core's hotkeys (Esc, p, m, g, /, digits, F-keys).
KEYS = {"A": (97, 4), "B": (98, 5), "Z": (122, 29), "START": (13, 40), "R": (114, 21), "L": (101, 8),
        "CU": (117, 24), "CD": (110, 17), "CL": (104, 11), "CR": (121, 28),
        "LEFT": (106, 13), "RIGHT": (108, 15), "UP": (105, 12), "DOWN": (107, 14)}
TYPE_INT, TYPE_FLOAT, TYPE_BOOL, TYPE_STRING = 1, 2, 3, 4
PTR_RDRAM = 1
RDRAM_SIZE = 0x800000

DEBUGFUNC = C.CFUNCTYPE(None, C.c_void_p, C.c_int, C.c_char_p)
STATEFUNC = C.CFUNCTYPE(None, C.c_void_p, C.c_int, C.c_int)
FRAMEFUNC = C.CFUNCTYPE(None, C.c_uint)


class Cheat(C.Structure):
    _fields_ = [("address", C.c_uint), ("value", C.c_int)]


def err(rc):
    return M64ERR[rc] if 0 <= rc < len(M64ERR) else str(rc)


@DEBUGFUNC
def on_debug(ctx, level, msg):
    if level <= 2:  # errors and warnings
        sys.stderr.write("[%s] %s\n" % (C.cast(ctx, C.c_char_p).value.decode(), msg.decode(errors="replace")))


@STATEFUNC
def on_state(ctx, param, value):
    pass


class Core:
    def __init__(self, m64p, cfgdir):
        self.lib = C.CDLL(os.path.join(m64p, "libmupen64plus.so.2"), mode=C.RTLD_GLOBAL)
        self.ctx = C.c_char_p(b"core")
        rc = self.lib.CoreStartup(0x020001, cfgdir.encode(), m64p.encode(), self.ctx, on_debug, None, on_state)
        if rc:
            raise SystemExit("CoreStartup: " + err(rc))
        self.lib.DebugMemGetPointer.restype = C.c_void_p
        self.plugins = []

    def set(self, section, name, value):
        h = C.c_void_p()
        self.lib.ConfigOpenSection(section.encode(), C.byref(h))
        if isinstance(value, float):
            v = C.c_float(value); t = TYPE_FLOAT
        elif isinstance(value, bool):
            v = C.c_int(int(value)); t = TYPE_BOOL
        elif isinstance(value, int):
            v = C.c_int(value); t = TYPE_INT
        else:
            v = C.create_string_buffer(value.encode()); t = TYPE_STRING
        rc = self.lib.ConfigSetParameter(h, name.encode(), t, C.byref(v) if t != TYPE_STRING else v)
        if rc:
            raise SystemExit("ConfigSetParameter %s/%s: %s" % (section, name, err(rc)))

    def cmd(self, c, i=0, p=None):
        return self.lib.CoreDoCommand(c, i, p)

    def attach(self, m64p, fname, ptype):
        lib = C.CDLL(os.path.join(m64p, fname))
        name = C.c_char_p(fname.encode())
        self.plugins.append((lib, name))
        rc = lib.PluginStartup(C.c_void_p(self.lib._handle), name, on_debug)
        if rc:
            raise SystemExit("PluginStartup %s: %s" % (fname, err(rc)))
        rc = self.lib.CoreAttachPlugin(ptype, C.c_void_p(lib._handle))
        if rc:
            raise SystemExit("CoreAttachPlugin %s: %s" % (fname, err(rc)))

    def rdram(self):
        p = self.lib.DebugMemGetPointer(PTR_RDRAM)
        return (C.c_uint32 * (RDRAM_SIZE // 4)).from_address(p) if p else None


def probe(core):
    print("DebugSetCallbacks:", err(core.lib.DebugSetCallbacks(None, None, None)))
    print("DebugSetRunState:", err(core.lib.DebugSetRunState(0)))
    print("DebugMemGetPointer(RDRAM):", hex(core.lib.DebugMemGetPointer(PTR_RDRAM) or 0))


def read_bytes(words, addr, length):
    """RDRAM bytes [addr, addr+length) in N64 (big-endian) order. The core stores 32-bit words natively."""
    phys = addr & 0x1FFFFFFF
    assert phys % 4 == 0 and length % 4 == 0
    a = phys // 4
    import array
    out = array.array("I", words[a:a + length // 4])
    if sys.byteorder == "little":
        out.byteswap()
    return out.tobytes()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("rom", nargs="?")
    ap.add_argument("--m64p", default="/opt/m64p")
    ap.add_argument("--frames", type=int, default=1200)
    ap.add_argument("--shots", default="", help="frames for PNG screenshots")
    ap.add_argument("--raw", default="", help="frames for raw PPM frames")
    ap.add_argument("--out", default=".")
    ap.add_argument("--emumode", type=int, default=2)
    ap.add_argument("--poke", action="append", default=[], help="ADDR=VALUE: 16-bit write at boot and on every VI")
    ap.add_argument("--dump", action="append", default=[], help="ADDR:LEN:FILE, written when the run stops")
    ap.add_argument("--dump-every", type=int, default=0, help="also write the dumps every N frames")
    ap.add_argument("--stall", type=int, default=30, help="stop when no frame is rendered for this many seconds")
    ap.add_argument("--hold", action="append", default=[],
                    help="FIRST-LAST:BUTTON: hold a button (or stick direction) from frame FIRST to LAST; "
                         "buttons: " + " ".join(KEYS))
    ap.add_argument("--write", action="append", default=[],
                    help="FRAME[-LAST]:ADDR:SIZE=VALUE: write 1, 2 or 4 bytes into RDRAM at that frame "
                         "(or each frame of a range)")
    ap.add_argument("--frame-word", type=lambda x: int(x, 0), default=0x8040003C,
                    help="RDRAM address where the frame number is written every frame (0: none)")
    ap.add_argument("--shot-on-tag", type=int, default=-1,
                    help="take raw frames and a screenshot 2 and 8 frames after the first 3 events of this probe tag")
    ap.add_argument("--shot-word", type=lambda x: int(x, 0), default=0,
                    help="RDRAM address of a shot request counter (runtime.c, focus mode): when it changes, take a "
                         "screenshot and a raw frame 2 frames later and log them with the label word after it "
                         "in OUT/shots.tsv (0: none)")
    ap.add_argument("--probe", action="store_true")
    a = ap.parse_args()

    cfg = os.path.join(a.out, ".m64cfg")
    os.makedirs(cfg, exist_ok=True)
    core = Core(a.m64p, cfg)
    if a.probe:
        probe(core)
        return
    core.set("Core", "R4300Emulator", a.emumode)
    core.set("Core", "ScreenshotPath", os.path.abspath(a.out))
    core.set("Core", "OnScreenDisplay", False)
    core.set("Core", "DisableExtraMem", False)  # 8 MB: the game uses 4 MB, the trace buffer is above it
    core.set("Video-General", "ScreenWidth", 320)
    core.set("Video-General", "ScreenHeight", 240)
    core.set("Video-General", "Fullscreen", False)

    rom = open(a.rom, "rb").read()
    buf = C.create_string_buffer(rom, len(rom))
    rc = core.cmd(CMD_ROM_OPEN, len(rom), buf)
    if rc:
        raise SystemExit("ROM_OPEN: " + err(rc))
    if a.poke:
        codes = []
        for p in a.poke:
            addr, val = (int(x, 0) for x in p.split("="))
            # 0xF1: once at boot (the core runs only boot codes in the first 60 VIs); 0x81: on every VI after
            codes.append(Cheat(0xF1000000 | (addr & 0xFFFFFF), val & 0xFFFF))
            codes.append(Cheat(0x81000000 | (addr & 0xFFFFFF), val & 0xFFFF))
        arr = (Cheat * len(codes))(*codes)
        rc = core.lib.CoreAddCheat(b"dyntrace", arr, len(codes))
        if rc:
            raise SystemExit("CoreAddCheat: " + err(rc))
    core.attach(a.m64p, "mupen64plus-video-rice.so", PLUGIN_GFX)
    # controller 1: the keyboard (input-sdl), so that --hold can press buttons and move the stick
    sec = "Input-SDL-Control1"
    core.set(sec, "version", 2.0)
    core.set(sec, "mode", 0)
    core.set(sec, "device", -1)
    core.set(sec, "name", "Keyboard")
    core.set(sec, "plugged", True)
    core.set(sec, "plugin", 1)
    core.set(sec, "mouse", False)
    core.set(sec, "AnalogDeadzone", "4096,4096")
    core.set(sec, "AnalogPeak", "32768,32768")
    for name, key in (("A Button", "A"), ("B Button", "B"), ("Z Trig", "Z"), ("Start", "START"),
                      ("R Trig", "R"), ("L Trig", "L"), ("C Button U", "CU"), ("C Button D", "CD"),
                      ("C Button L", "CL"), ("C Button R", "CR")):
        core.set(sec, name, "key(%d)" % KEYS[key][0])
    for name in ("DPad U", "DPad D", "DPad L", "DPad R"):
        core.set(sec, name, "")
    core.set(sec, "X Axis", "key(%d,%d)" % (KEYS["LEFT"][0], KEYS["RIGHT"][0]))
    core.set(sec, "Y Axis", "key(%d,%d)" % (KEYS["UP"][0], KEYS["DOWN"][0]))
    for i in (2, 3, 4):
        core.set("Input-SDL-Control%d" % i, "version", 2.0)
        core.set("Input-SDL-Control%d" % i, "plugged", False)
    core.attach(a.m64p, "mupen64plus-input-sdl.so", PLUGIN_INPUT)
    core.attach(a.m64p, "mupen64plus-rsp-hle.so", PLUGIN_RSP)  # audio: the core's dummy

    shots = {int(x) for x in a.shots.split(",") if x}
    raws = {int(x) for x in a.raw.split(",") if x}
    dumps = []
    for d in a.dump:
        addr, length, path = d.split(":", 2)
        dumps.append((int(addr, 0), int(length, 0), path))
    events = {}  # frame -> [(command, key)]
    for h in a.hold:
        rng, button = h.split(":")
        first, last = (int(x) for x in rng.split("-"))
        events.setdefault(first, []).append((CMD_SEND_SDL_KEYDOWN, KEYS[button.upper()][1]))
        events.setdefault(last, []).append((CMD_SEND_SDL_KEYUP, KEYS[button.upper()][1]))
    writes = {}
    for wr in a.write:
        where, val = wr.split("=")
        frame, addr, size = where.split(":")
        first, _, last = frame.partition("-")
        for f in range(int(first), int(last or first) + 1):
            writes.setdefault(f, []).append((int(addr, 0), int(size), int(val, 0)))

    def poke_now(addr, size, val):
        words = core.rdram()
        phys = addr & 0x1FFFFFFF
        for k in range(size):  # big-endian bytes into the host's native 32-bit words
            b = (val >> (8 * (size - 1 - k))) & 0xFF
            p = phys + k
            sh = (3 - (p & 3)) * 8
            words[p >> 2] = (words[p >> 2] & ~(0xFF << sh) & 0xFFFFFFFF) | (b << sh)
    t0 = time.time()
    state = {"last": 0}

    def write_dumps():
        words = core.rdram()
        for addr, length, path in dumps:
            with open(path + ".tmp", "wb") as f:
                f.write(read_bytes(words, addr, length))
            os.replace(path + ".tmp", path)

    def read_screen(n):
        pix = C.create_string_buffer(640 * 480 * 3)
        if core.cmd(CMD_READ_SCREEN, 0, pix) == 0:
            data = pix.raw
            w, h = 320, 240
            with open(os.path.join(a.out, "raw%06d.ppm" % n), "wb") as f:
                f.write(b"P6 %d %d 255\n" % (w, h))
                # the plugin returns rows bottom-up
                rows = [data[y * w * 3:(y + 1) * w * 3] for y in range(h)]
                f.write(b"".join(reversed(rows)))

    @FRAMEFUNC
    def on_frame(n):
        if state["last"] == 0:
            off = C.c_int(0)  # run as fast as the host can
            core.cmd(CMD_CORE_STATE_SET, CORE_SPEED_LIMITER, C.byref(off))
        state["last"] = n
        for c, key in events.get(n, ()):
            core.cmd(c, key)
        for addr, size, val in writes.get(n, ()):
            poke_now(addr, size, val)
        if a.frame_word:  # the frame number, for the trace code (runtime.c reads it)
            words = core.rdram()
            if words is not None:
                words[(a.frame_word & 0x1FFFFFFF) >> 2] = n
        if a.shot_on_tag >= 0:
            words = core.rdram()
            cnt = words[(0x400400 >> 2) + a.shot_on_tag] if words is not None else 0
            if cnt > state.get("tagcount", 0) and state.get("tagshots", 0) < 3:
                state["tagshots"] = state.get("tagshots", 0) + 1
                shots.update((n + 2, n + 8))
                raws.update((n + 2, n + 8))
            state["tagcount"] = cnt
        if a.shot_word:
            words = core.rdram()
            req = words[(a.shot_word & 0x1FFFFFFF) >> 2] if words is not None else 0
            if req != state.get("req", 0):
                state["req"] = req
                label = words[((a.shot_word & 0x1FFFFFFF) >> 2) + 1]
                shots.add(n + 2)
                raws.add(n + 2)
                state.setdefault("labels", {})[n + 2] = label
        if n + 1 in shots:
            core.cmd(CMD_TAKE_NEXT_SCREENSHOT)
            state["png"] = state.get("png", -1) + 1
            if n + 1 in state.get("labels", {}):
                with open(os.path.join(a.out, "shots.tsv"), "a") as f:
                    f.write("%d\t0x%08X\tconker_bfd-%03d.png\traw%06d.ppm\n" % (
                        n + 1, state["labels"][n + 1], state["png"], n + 1))
        if n in raws:
            read_screen(n)
        if a.dump_every and n and n % a.dump_every == 0:
            write_dumps()
        if n >= a.frames:
            core.cmd(CMD_STOP)

    core.cmd(CMD_SET_FRAME_CALLBACK, 0, C.cast(on_frame, C.c_void_p))

    def watchdog():  # the frame callback runs only for rendered frames: stop a run that renders none
        seen = (-1, time.time())
        while not state.get("done"):
            time.sleep(1)
            if state["last"] != seen[0]:
                seen = (state["last"], time.time())
            elif time.time() - seen[1] > a.stall:
                state["stalled"] = True
                core.cmd(CMD_STOP)
                return
    import threading
    threading.Thread(target=watchdog, daemon=True).start()
    rc = core.cmd(CMD_EXECUTE)
    state["done"] = True
    dt = time.time() - t0
    write_dumps()
    print("m64run: stopped at frame %d after %.1f s (EXECUTE: %s)%s" % (
        state["last"], dt, err(rc), " STALLED: no frame for %d s" % a.stall if state.get("stalled") else ""))
    core.cmd(CMD_ROM_CLOSE)
    if state.get("stalled") or rc:
        sys.exit(3)


if __name__ == "__main__":
    main()
