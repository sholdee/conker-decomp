#!/usr/bin/env python3
"""fidrun.py: the emulator front end of tools/fidelity (Python ctypes, no other packages).

It boots a ROM headless in mupen64plus with an LLE RSP plugin (cxd4) and a software RDP plugin
(angrylion-rdp-plus), and captures what the RDP drew: the game's 16-bit frame buffer, read from the
emulated RDRAM. It reuses the core wrapper of tools/dyntrace/m64run.py.

Two ways to capture:
  --fb LIST     frames at which to save the frame buffer that the VI shows (any ROM).
  --plan FILE   a capture plan (JSON, written by fidelity.sh from scenes.json) for a ROM built with
                fidelity.c: this script places the camera, hides actors and drops parts of the frame
                through the mailbox at 0x80400100, asks the game for a capture, and saves the frame
                buffer, the Z buffer and all 8 MB of RDRAM while the game thread waits. The RDRAM copy
                is the state that the saved frame was built from.

Usage (inside the image of tools/fidelity/Containerfile, under xvfb-run):
  fidrun.py ROM --frames N --out DIR [--fb 600,900] [--plan plan.json] [--poke ADDR=VALUE ...]
A frame is one graphics task, as in tools/dyntrace: the core calls the frame callback when the RSP has run one.

The plan: {"level": n, "start": game frames to wait in the level before the first step,
           "steps": [{"name": ..., "focus": "slot:0" | "type:0x5A" | null, "flags": n, "layers": n,
                      "settle": game frames to wait before the capture,
                      "poke": [{"at": "SYMBOL" | "*POINTER_SYMBOL" | "find:HEXBYTES", "offset": n, "size": 1|2|4, "value": n}],
                      "cam": null | {"eye": [x, y, z], "at": [x, y, z]}
                             | {"view": 0-3, "zoom": 1.0}       (around the focus actor, as dyntrace --focus)
                             | {"orbit": [yaw degrees, pitch degrees, distance], "lift": y}  (around the player)
                     }]}
flags and layers are the mailbox words 0x3C and 0x40 (fidelity.c).
"""
import argparse
import ctypes as C
import json
import math
import os
import struct
import sys
import threading
import time
import zlib

sys.path.insert(0, os.environ.get("DYNTRACE_DIR", "/dyntrace"))
import m64run  # noqa: E402  (tools/dyntrace/m64run.py)

PTR_VI_REG = 4
VI_STATUS, VI_ORIGIN, VI_WIDTH = 0, 1, 2
MAILBOX = 0x80400100  # fidelity.c


def png(path, w, h, rgb):
    """Writes 8-bit RGB rows (top first) as a PNG."""
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def rgba5551_to_rgb(data, w, h):
    """Big-endian RGBA5551 to 8-bit RGB, each 5-bit channel shifted left by 3 (no low-bit fill): the
    values that the RDP wrote, on the scale 0-248."""
    out = bytearray(w * h * 3)
    for i in range(w * h):
        v = (data[2 * i] << 8) | data[2 * i + 1]
        out[3 * i] = (v >> 11 & 31) << 3
        out[3 * i + 1] = (v >> 6 & 31) << 3
        out[3 * i + 2] = (v >> 1 & 31) << 3
    return bytes(out)


def f32bits(x):
    return struct.unpack(">I", struct.pack(">f", x))[0]


def bits2f(v):
    return struct.unpack(">f", struct.pack(">I", v & 0xFFFFFFFF))[0]


class Ram:
    """Big-endian reads and writes on the core's RDRAM (stored as native 32-bit words)."""

    def __init__(self, words):
        self.w = words

    def u32(self, addr):
        return self.w[(addr & 0x1FFFFFFF) >> 2]

    def set32(self, addr, val):
        self.w[(addr & 0x1FFFFFFF) >> 2] = val & 0xFFFFFFFF

    def u16(self, addr):
        return (self.u32(addr & ~3) >> (16 if not addr & 2 else 0)) & 0xFFFF

    def s16(self, addr):
        v = self.u16(addr)
        return v - 0x10000 if v & 0x8000 else v

    def u8(self, addr):
        return (self.u32(addr & ~3) >> ((3 - (addr & 3)) * 8)) & 0xFF

    def set8(self, addr, val):
        sh = (3 - (addr & 3)) * 8
        self.set32(addr & ~3, (self.u32(addr & ~3) & ~(0xFF << sh)) | ((val & 0xFF) << sh))

    def write(self, addr, size, val):
        """Writes `size` bytes, big-endian."""
        for k in range(size):
            self.set8(addr + k, val >> (8 * (size - 1 - k)))

    def f32(self, addr):
        return bits2f(self.u32(addr))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("rom")
    ap.add_argument("--m64p", default="/opt/m64p")
    ap.add_argument("--frames", type=int, default=1200, help="stop at this frame (a plan stops when it is done)")
    ap.add_argument("--out", default=".")
    ap.add_argument("--fb", default="", help="frames at which to save the shown frame buffer")
    ap.add_argument("--plan", default="", help="the capture plan (JSON)")
    ap.add_argument("--symbols", default="", help="the symbols of the ROM (nm output), for the pokes of a plan")
    ap.add_argument("--poke", action="append", default=[], help="ADDR=VALUE: 16-bit write at boot and on every VI")
    ap.add_argument("--hold", action="append", default=[], help="FIRST-LAST:BUTTON")
    ap.add_argument("--vi-mode", type=int, default=1, help="angrylion VI mode for the window (1: unfiltered)")
    ap.add_argument("--workers", type=int, default=4, help="angrylion worker threads")
    ap.add_argument("--emumode", type=int, default=2, help="0 pure interpreter, 1 cached interpreter, 2 dynarec")
    ap.add_argument("--rsp", default="mupen64plus-rsp-cxd4.so")
    ap.add_argument("--gfx", default="mupen64plus-video-angrylion-plus.so")
    ap.add_argument("--stall", type=int, default=60)
    ap.add_argument("--frame-word", type=lambda x: int(x, 0), default=0x8040003C)
    a = ap.parse_args()
    plan = json.load(open(a.plan)) if a.plan else None
    symbols = {}
    if a.symbols:
        for line in open(a.symbols):
            f = line.split()
            if len(f) == 3:
                symbols[f[2]] = int(f[0], 16)

    cfg = os.path.join(a.out, ".m64cfg")
    os.makedirs(cfg, exist_ok=True)
    core = m64run.Core(a.m64p, cfg)
    core.set("Core", "R4300Emulator", a.emumode)
    core.set("Core", "OnScreenDisplay", False)
    core.set("Core", "DisableExtraMem", False)
    core.set("Video-General", "ScreenWidth", 640)
    core.set("Video-General", "ScreenHeight", 480)
    core.set("Video-General", "Fullscreen", False)
    sec = "Video-AngrylionPlus"
    core.set(sec, "Parallel", True)
    core.set(sec, "NumWorkers", a.workers)
    core.set(sec, "BusyLoop", False)
    core.set(sec, "ViMode", a.vi_mode)
    core.set(sec, "ViInterpolation", 0)
    core.set(sec, "ViVsync", False)
    core.set(sec, "DpCompat", 2)  # the slow, most compatible setting
    sec = "rsp-cxd4"
    core.set(sec, "DisplayListToGraphicsPlugin", False)  # LLE: the RSP runs the graphics microcode
    core.set(sec, "AudioListToAudioPlugin", False)
    core.set(sec, "WaitForCPUHost", False)
    core.set(sec, "SupportCPUSemaphoreLock", False)

    rom = open(a.rom, "rb").read()
    buf = C.create_string_buffer(rom, len(rom))
    rc = core.cmd(m64run.CMD_ROM_OPEN, len(rom), buf)
    if rc:
        raise SystemExit("ROM_OPEN: " + m64run.err(rc))
    if a.poke:
        codes = []
        for p in a.poke:
            addr, val = (int(x, 0) for x in p.split("="))
            codes.append(m64run.Cheat(0xF1000000 | (addr & 0xFFFFFF), val & 0xFFFF))
            codes.append(m64run.Cheat(0x81000000 | (addr & 0xFFFFFF), val & 0xFFFF))
        arr = (m64run.Cheat * len(codes))(*codes)
        rc = core.lib.CoreAddCheat(b"fidelity", arr, len(codes))
        if rc:
            raise SystemExit("CoreAddCheat: " + m64run.err(rc))
    core.attach(a.m64p, a.gfx, m64run.PLUGIN_GFX)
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
    K = m64run.KEYS
    for name, key in (("A Button", "A"), ("B Button", "B"), ("Z Trig", "Z"), ("Start", "START"),
                      ("R Trig", "R"), ("L Trig", "L"), ("C Button U", "CU"), ("C Button D", "CD"),
                      ("C Button L", "CL"), ("C Button R", "CR")):
        core.set(sec, name, "key(%d)" % K[key][0])
    for name in ("DPad U", "DPad D", "DPad L", "DPad R"):
        core.set(sec, name, "")
    core.set(sec, "X Axis", "key(%d,%d)" % (K["LEFT"][0], K["RIGHT"][0]))
    core.set(sec, "Y Axis", "key(%d,%d)" % (K["UP"][0], K["DOWN"][0]))
    for i in (2, 3, 4):
        core.set("Input-SDL-Control%d" % i, "version", 2.0)
        core.set("Input-SDL-Control%d" % i, "plugged", False)
    core.attach(a.m64p, "mupen64plus-input-sdl.so", m64run.PLUGIN_INPUT)
    core.attach(a.m64p, a.rsp, m64run.PLUGIN_RSP)

    fbs = {int(x) for x in a.fb.split(",") if x}
    events = {}
    for h in a.hold:
        rng, button = h.split(":")
        first, last = (int(x) for x in rng.split("-"))
        events.setdefault(first, []).append((m64run.CMD_SEND_SDL_KEYDOWN, K[button.upper()][1]))
        events.setdefault(last, []).append((m64run.CMD_SEND_SDL_KEYUP, K[button.upper()][1]))

    # the plan's state: step index, the game frame at which the step began, the phase of the step
    st = {"last": 0, "step": 0, "since": None, "phase": "level", "wait": 0, "captures": [], "found": {}}
    t0 = time.time()

    def vi_regs():
        p = core.lib.DebugMemGetPointer(PTR_VI_REG)
        return list((C.c_uint32 * 14).from_address(p)) if p else None

    def save_fb(name, words, addr, w, h):
        data = m64run.read_bytes(words, addr, (w * h * 2 + 3) & ~3)
        png(os.path.join(a.out, name), w, h, rgba5551_to_rgb(data, w, h))

    def actor_info(ram, p):
        off = lambda k: ram.u32(MAILBOX + k)  # noqa: E731
        x = p + off(0x90)
        return {"addr": p, "pos": [ram.f32(x), ram.f32(x + 4), ram.f32(x + 8)], "langle": ram.u16(p + off(0x94)),
                "hitHeight": ram.s16(p + off(0x98)), "bodyRadius": ram.s16(p + off(0x9C)),
                "bodyHeight": ram.s16(p + off(0xA0)), "boneMatrices": ram.u32(p + off(0xA4)),
                "characterType": ram.u8(p + off(0xA8)), "type": ram.u32(p + off(0xAC)), "alpha": ram.u8(p + 7),
                "hiddenParts": ram.u32(p + off(0xB0)), "lod": ram.u8(p + off(0xB4))}

    def camera_for(ram, step):
        """The eye and target of a step, or None for the game's own camera."""
        cam = step.get("cam")
        if not cam:
            return None
        if "eye" in cam:
            return cam["eye"], cam["at"]
        if "view" in cam:  # as dyn_focusStep of tools/dyntrace/runtime.c, with a zoom
            p = ram.u32(MAILBOX + 0x34)
            if not p:
                return None
            t = actor_info(ram, p)
            size = max(t["bodyHeight"], t["bodyRadius"] * 2, t["hitHeight"], 50.0)
            dist = (size * 2.5 + 100.0) * cam.get("zoom", 1.0)
            ang = ((t["langle"] + cam["view"] * 0x4000) & 0xFFFF) * (2 * math.pi / 65536.0)
            x, y, z = t["pos"]
            return ([x + math.sin(ang) * dist, y + size * 0.8 + dist * 0.3, z + math.cos(ang) * dist],
                    [x, y + size * 0.5, z])
        if "orbit" in cam:  # around the player: yaw and pitch in degrees (world axes), distance
            t = actor_info(ram, ram.u32(MAILBOX + 0x60))
            yaw, pitch, dist = cam["orbit"]
            yaw, pitch = math.radians(yaw), math.radians(pitch)
            x, y, z = t["pos"]
            y += cam.get("lift", 0.0)
            return ([x + math.sin(yaw) * math.cos(pitch) * dist, y + math.sin(pitch) * dist,
                     z + math.cos(yaw) * math.cos(pitch) * dist], [x, y, z])
        raise SystemExit("bad cam in step %r" % step.get("name"))

    def apply_pokes(ram, step):
        """A step's "poke" list: {"at", "offset", "size", "value"}. "at" is SYMBOL, *SYMBOL (the pointer stored
        there) or find:HEXBYTES (the one place in the lower 4 MB of RDRAM that holds these bytes). Prefer a symbol plus an
        offset: IDO writes no symbol for a file-static table, so address it from the next listed symbol (the fog
        scenes reach gFogPresets, fog.c, as D_8008CD00 - 144), because find: puts game bytes in the plan. The pokes change game state for a test (fog that no level of the ROM has)."""
        for p in step.get("poke", ()):
            at = p["at"]
            if at.startswith("find:"):
                if at not in st["found"]:
                    data = m64run.read_bytes(ram.w, 0x80000000, 0x400000)
                    pat = bytes.fromhex(at[5:])
                    k = data.find(pat)
                    if k < 0 or data.find(pat, k + 1) >= 0:
                        raise SystemExit("poke: %s is not in RDRAM exactly once" % at)
                    st["found"][at] = 0x80000000 + k
                addr = st["found"][at]
            else:
                name = at.lstrip("*")
                if name not in symbols:
                    raise SystemExit("poke: no symbol %s (--symbols)" % name)
                addr = symbols[name]
                if at.startswith("*"):
                    addr = ram.u32(addr)
                    if not 0x80000400 <= addr < 0x80400000:
                        continue
            ram.write(addr + p.get("offset", 0), p.get("size", 4), p["value"])

    def run_plan(n, words):
        ram = Ram(words)
        if ram.u32(MAILBOX) != 0x46494421:
            return
        gframe = ram.u32(MAILBOX + 0x88)
        if st.get("logged") != (st["phase"], st["step"]):  # the progress of the plan, for emu.log
            st["logged"] = (st["phase"], st["step"])
            print("fidrun: frame %d, game frame %d, level %d: step %d, %s" % (
                n, gframe, ram.u32(MAILBOX + 0x70), st["step"], st["phase"]), flush=True)
        if st["phase"] == "level":  # wait for the level, then for `start` game frames
            if ram.u32(MAILBOX + 0x70) != plan["level"]:
                st["since"] = None
                return
            if st["since"] is None:
                st["since"] = gframe
            if gframe - st["since"] < plan.get("start", 300):
                return
            st["phase"] = "setup"
        if st["step"] >= len(plan["steps"]):
            core.cmd(m64run.CMD_STOP)
            return
        step = plan["steps"][st["step"]]
        if st["phase"] == "setup":
            focus = step.get("focus")
            code = 0
            if focus:
                kind, _, val = focus.partition(":")
                code = (0x100 | int(val, 0)) if kind == "slot" else int(val, 0) + 1
            ram.set32(MAILBOX + 0x30, code)
            ram.set32(MAILBOX + 0x3C, step.get("flags", 0) & ~0x10)
            ram.set32(MAILBOX + 0x40, step.get("layers", 0))
            st["since"] = gframe
            st["phase"] = "settle"
            return
        if st["phase"] == "settle":
            apply_pokes(ram, step)
            cam = camera_for(ram, step)
            if cam:
                for k, v in enumerate(cam[0] + cam[1]):
                    ram.set32(MAILBOX + 0x44 + 4 * k, f32bits(v))
                ram.set32(MAILBOX + 0x3C, step.get("flags", 0) | 0x10)
            st["cam"] = cam
            if step.get("focus") and not ram.u32(MAILBOX + 0x34):
                if gframe - st["since"] > step.get("wait", 200):
                    st["captures"].append({"name": step["name"], "error": "no actor for focus %s" % step["focus"]})
                    st["step"] += 1
                    st["phase"] = "setup"
                return
            if gframe - st["since"] >= step.get("settle", 12):
                ram.set32(MAILBOX + 0x2C, 1)
                st["phase"] = "request"
            return
        # "request": serve_capture, on the watchdog thread

    def serve_capture():
        """Saves the capture that the game asked for and lets the game thread go on. The game thread waits in
        dyn_fidHold, so it sends no graphics task and the core calls no frame callback: this runs on the
        watchdog thread. RDRAM does not change while the game thread waits, except for the scheduler's swap."""
        words = core.rdram()
        ram = Ram(words)
        req = ram.u32(MAILBOX + 4)
        if req == ram.u32(MAILBOX + 8):
            return
        step = plan["steps"][st["step"]]
        vi = vi_regs()
        fb = ram.u32(MAILBOX + 0x10)
        shown = 0x80000000 | (vi[VI_ORIGIN] & 0xFFFFFF)
        w, h = ram.u32(MAILBOX + 0x18), ram.u32(MAILBOX + 0x1C)
        # wait until the VI shows the requested frame (its task ran and the buffer was swapped), then a little more
        st["wait"] = st["wait"] + 1 if fb <= shown < fb + 4 * w else 0
        if st["wait"] < 10:
            return
        st["wait"] = 0
        tag = step["name"]
        save_fb(tag + ".png", words, fb, w, h)
        with open(os.path.join(a.out, tag + ".fb.bin"), "wb") as f:
            f.write(m64run.read_bytes(words, fb, (w * h * 2 + 3) & ~3))
        with open(os.path.join(a.out, tag + ".z.bin"), "wb") as f:
            f.write(m64run.read_bytes(words, ram.u32(MAILBOX + 0x14), (w * h * 2 + 3) & ~3))
        with open(os.path.join(a.out, tag + ".ram.bin"), "wb") as f:
            f.write(m64run.read_bytes(words, 0x80000000, 0x800000))
        target = ram.u32(MAILBOX + 0x34)
        st["captures"].append({
            "name": tag, "frame": st["last"], "gameFrame": ram.u32(MAILBOX + 0x88), "level": ram.u32(MAILBOX + 0x70),
            "width": w, "height": h, "frameBuffer": fb, "zBuffer": ram.u32(MAILBOX + 0x14),
            "displayList": ram.u32(MAILBOX + 0x20), "displayListEnd": ram.u32(MAILBOX + 0x24),
            "viRegs": ["%08X" % x for x in vi], "flags": step.get("flags", 0), "layers": step.get("layers", 0),
            "camera": {"eye": st["cam"][0], "at": st["cam"][1]} if st.get("cam") else None,
            "focus": dict(actor_info(ram, target), slot=ram.u32(MAILBOX + 0x38)) if target else None,
            "player": actor_info(ram, ram.u32(MAILBOX + 0x60)),
            "levelDisplayLists": [ram.u32(MAILBOX + 0x78 + 4 * k) for k in range(4)],
        })
        with open(os.path.join(a.out, "captures.json"), "w") as f:
            json.dump(st["captures"], f, indent=1)
        print("fidrun: saved %s" % tag, flush=True)
        st["step"] += 1
        st["phase"] = "setup"
        st["served_at"] = time.time()
        ram.set32(MAILBOX + 8, req)  # the game thread goes on

    @m64run.FRAMEFUNC
    def on_frame(n):
        if st["last"] == 0:
            off = C.c_int(0)
            core.cmd(m64run.CMD_CORE_STATE_SET, m64run.CORE_SPEED_LIMITER, C.byref(off))
        st["last"] = n
        st["incb"] = n
        for c, key in events.get(n, ()):
            core.cmd(c, key)
        words = core.rdram()
        if words is None:
            return
        if a.frame_word:
            words[(a.frame_word & 0x1FFFFFFF) >> 2] = n
        if n in fbs:
            vi = vi_regs()
            w = vi[VI_WIDTH] or 320
            # the VI origin is one line below the start of the buffer (libultra's mode tables)
            save_fb("fb%06d.png" % n, words, (vi[VI_ORIGIN] & 0xFFFFFF) - 2 * w, w, 240)
        if plan:
            try:
                run_plan(n, words)
            except BaseException as e:  # an exception in a ctypes callback is otherwise only printed
                st["error"] = repr(e)
                core.cmd(m64run.CMD_STOP)
        if n >= a.frames:
            core.cmd(m64run.CMD_STOP)
        st["incb"] = None

    core.cmd(m64run.CMD_SET_FRAME_CALLBACK, 0, C.cast(on_frame, C.c_void_p))

    def watchdog():
        seen = (-1, time.time())
        while not st.get("done"):
            time.sleep(0.02)
            if plan and st["phase"] == "request":
                try:
                    serve_capture()
                except Exception as e:
                    st["error"] = repr(e)
                    core.cmd(m64run.CMD_STOP)
                    return
            if st["last"] != seen[0] or time.time() - st.get("served_at", 0) < 1:
                seen = (st["last"], time.time())
            elif time.time() - seen[1] > a.stall:
                st["stalled"] = True
                ram = Ram(core.rdram())
                print("fidrun: stalled; mailbox: " + " ".join("%08X" % ram.u32(MAILBOX + 4 * k) for k in range(16)),
                      "in callback: %s" % st.get("incb"), flush=True)
                core.cmd(m64run.CMD_STOP)
                return
    threading.Thread(target=watchdog, daemon=True).start()
    rc = core.cmd(m64run.CMD_EXECUTE)
    st["done"] = True
    done = plan is None or st["step"] >= len(plan["steps"])
    print("fidrun: stopped at frame %d after %.1f s, %d capture(s) (EXECUTE: %s)%s%s%s" % (
        st["last"], time.time() - t0, len([c for c in st["captures"] if "error" not in c]), m64run.err(rc),
        " STALLED: no frame for %d s" % a.stall if st.get("stalled") else "",
        "" if done else " PLAN NOT DONE: step %d, phase %s" % (st["step"], st["phase"]),
        " ERROR: " + st["error"] if st.get("error") else ""))
    core.cmd(m64run.CMD_ROM_CLOSE)
    if st.get("stalled") or rc or not done or st.get("error"):
        sys.exit(3)


if __name__ == "__main__":
    main()
