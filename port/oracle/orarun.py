#!/usr/bin/env python3
"""orarun.py: the emulator front end of port/oracle (Python ctypes, no other packages).

It boots the oracle's test ROM headless in the reference emulator (the mupen64plus 2.6.0 core of the
tools/dyntrace image, with its Rice video, HLE RSP and input-sdl plugins), presses the --hold buttons, and
drains the ring of oracle.c once per rendered frame into OUT/stream.bin (little-endian 32-bit words, the
records exactly as the game wrote them). At frame --frames it drains a last time, inside the frame callback,
and stops. It reuses the core wrapper of tools/dyntrace/m64run.py.

Settings that make two runs equal (README.md, "Repeatability"): RandomizeInterrupt off, a fixed CPU core
(--emumode), an empty save directory for each run, and nothing that the host clock decides reaches the game.

The save hardware (README.md, "The emulator"): the core takes a ROM's settings from mupen64plus.ini by the ROM's
MD5, and the test ROM is not in it. orarun.py gives the core a data directory of its own, with the image's files
and an ini that adds the test ROM with the settings of the retail ROM's entry (EEPROM 16K). It reads the settings
back from the core and stops if the save type is not EEPROM 16K.

--replay REC: replay mode (README.md, "Replay"). The game waits in dyn_orInit; a thread of this program then
writes the main thread's input records of the recording REC to 0x80430000 (orc.input_words), and the game reads
them in place of the real reads. The run stops at the replay's first error (status 4), or with status 0 when
the game asks for an input after the last one (--frames is then only a limit).

--load ADDR:FILE: the trace code and the state table (oracle.py check writes them to BUILD/load/). They are written
into the upper RAM once, before the first instruction: at the core's message "Starting R4300 emulator", which
r4300_execute writes after the power-on (which clears the RDRAM) and the boot of the PIF, on the emulation thread.
Init code calls the wrappers of the trace code before the first VI (README.md, "The hooks"). They are not written again: at each frame
and at the end, the front end compares the RAM with them and stops the run with status 3 if something overwrote
them. The header's code_crc is the CRC32 of the trace code as it is in the RAM at the end.
--guard FILE: the addresses of the game's memory layout (oracle.py check): at each frame and at the end, the run
stops with status 3 if the game's memory reaches the upper RAM (README.md, "The trace code", the memory guard).

Usage (inside the tools/dyntrace image, under xvfb-run):
  orarun.py ROM --frames N --out DIR --load ADDR:FILE ... [--poke ADDR=VALUE ...] [--hold FIRST-LAST:BUTTON ...]
            [--guard FILE] [--emumode 2] [--randomize-interrupt 0] [--replay REC] [--dump FRAME:FILE]
"""
import argparse
import hashlib
import ctypes as C
import json
import os
from pathlib import Path
import shutil
import signal
import struct
import sys
import tempfile
import threading
import time
import zlib

sys.path.insert(0, os.environ.get("DYNTRACE_DIR", "/dyntrace"))
import m64run  # noqa: E402  (tools/dyntrace/m64run.py)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import orc  # noqa: E402
import route  # noqa: E402
import live_movie  # noqa: E402

RETAIL_MD5 = "00E2920665F2329B95797A7EAABC2390"  # Conker's Bad Fur Day (U) in mupen64plus.ini
ORACLE_GOODNAME = "Conker oracle test ROM"
CMD_ROM_GET_SETTINGS = 4
PLUGIN_AUDIO = 3
SAVE_EEPROM_16K = 1
IN_BASE = 0x80430000      # oracle.c: ORC_IN
IN_WORDS = 0xB4000
LOADS = (0x80410000, 0x80420000)  # oracle.py: ORC_CODE, ORC_TAB


class RomSettings(C.Structure):  # m64p_rom_settings (api/m64p_types.h of the 2.6.0 core)
    _fields_ = [("goodname", C.c_char * 256), ("md5", C.c_char * 33), ("savetype", C.c_ubyte),
                ("status", C.c_ubyte), ("players", C.c_ubyte), ("rumble", C.c_ubyte),
                ("transferpak", C.c_ubyte), ("mempak", C.c_ubyte), ("biopak", C.c_ubyte),
                ("disableextramem", C.c_ubyte), ("countperop", C.c_uint), ("sidmaduration", C.c_uint),
                ("aidmamodifier", C.c_uint)]


class Core(m64run.Core):
    """m64run.Core with a data directory of its own (m64run.Core uses the library directory)."""
    def __init__(self, m64p, cfgdir, datadir):
        self.lib = C.CDLL(os.path.join(m64p, "libmupen64plus.so.2"), mode=C.RTLD_GLOBAL)
        self.ctx = C.c_char_p(b"core")
        rc = self.lib.CoreStartup(0x020001, cfgdir.encode(), datadir.encode(), self.ctx, ON_DEBUG, None,
                                  m64run.on_state)
        if rc:
            raise SystemExit("CoreStartup: " + m64run.err(rc))
        self.lib.DebugMemGetPointer.restype = C.c_void_p
        self.plugins = []
        START[0] = self.lib


START = [None, []]  # the core library, and the (address, words) of each --load file, for on_debug


def on_debug(ctx, level, msg):
    """The core's messages: errors and warnings to stderr, as m64run.on_debug. At "Starting R4300 emulator" (the
    RDRAM is powered on, no instruction ran yet) it writes the --load files into the RDRAM, which the core keeps as
    host-order words."""
    m64run.on_debug(ctx, level, msg)
    if START[1] and msg.startswith(b"Starting R4300 emulator"):
        ram = (C.c_uint32 * (8 << 18)).from_address(START[0].DebugMemGetPointer(m64run.PTR_RDRAM))
        for addr, words in START[1]:
            base = (addr & 0x7FFFFF) // 4
            for k, w in enumerate(words):
                ram[base + k] = w
        START[1] = []


ON_DEBUG = m64run.DEBUGFUNC(on_debug)


def data_dir(m64p, rom):
    """A data directory: links to the files of m64p, and a mupen64plus.ini that adds the test ROM with the keys of
    the retail ROM's entry (its CRC is the test ROM's own)."""
    d = tempfile.mkdtemp(prefix="orarun-data-")
    for name in os.listdir(m64p):
        if name != "mupen64plus.ini":
            os.symlink(os.path.join(m64p, name), os.path.join(d, name))
    ini = open(os.path.join(m64p, "mupen64plus.ini"), encoding="latin-1").read()
    start = ini.index("[%s]" % RETAIL_MD5)
    end = ini.find("\n[", start + 1)
    keys = [x for x in ini[start:end].splitlines()[1:] if "=" in x and not x.startswith(("GoodName=", "CRC="))]
    entry = ["[%s]" % hashlib.md5(rom).hexdigest().upper(), "GoodName=" + ORACLE_GOODNAME,
             "CRC=%08X %08X" % struct.unpack(">II", rom[0x10:0x18])] + keys
    with open(os.path.join(d, "mupen64plus.ini"), "w", encoding="latin-1") as f:
        f.write(ini.rstrip("\n") + "\n\n" + "\n".join(entry) + "\n")
    return d, keys

HDR = 0x80400200          # oracle.c: the header of the ring
RING = 0x80780000
RING_SIZE = 0x80000
FRAME_WORD = 0x8040003C   # tools/dyntrace/runtime.c: the frame number, written by the front end


def seed_eeprom(save, image=b"\xff" * 2048):
    # The pinned core opens a nonempty GoodName.eep first (main.c, get_eeprom_path).
    with (Path(save) / (ORACLE_GOODNAME + ".eep")).open("xb") as file:
        file.write(image)


def boot_inputs(recipe_path, holds, pokes):
    if recipe_path is None:
        return holds, pokes, None
    recipe = route.recording_recipe(recipe_path)
    if holds or pokes:
        raise ValueError("a normal route supplies its own holds and accepts no game pokes")
    return recipe["input"].get("holds", []), [], route.recipe_sha256(recipe)


def attach_keyboard(core, m64p, K):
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
        core.set(sec, name, "key(%d)" % K[key][0])
    for name in ("DPad U", "DPad D", "DPad L", "DPad R"):
        core.set(sec, name, "")
    core.set(sec, "X Axis", "key(%d,%d)" % (K["LEFT"][0], K["RIGHT"][0]))
    core.set(sec, "Y Axis", "key(%d,%d)" % (K["UP"][0], K["DOWN"][0]))
    for i in (2, 3, 4):
        core.set("Input-SDL-Control%d" % i, "version", 2.0)
        core.set("Input-SDL-Control%d" % i, "plugged", False)
    core.attach(m64p, "mupen64plus-input-sdl.so", m64run.PLUGIN_INPUT)


def render_watchdog(st, core, paced_movie, timeout):
    """Monitor rendered callbacks without touching guest memory or changing emulator speed."""
    if timeout is None:
        timeout = 150 if paced_movie else 60
    last_frame = st["last"]
    last_change = time.monotonic()
    warned = False
    while True:
        time.sleep(1)
        if st.get("done") or st["finished"]:
            return
        now = time.monotonic()
        elapsed = now - last_change
        frame = st["last"]
        if frame != last_frame:
            if warned:
                print(f"orarun: rendering resumed at callback {frame} after {elapsed:.0f} seconds.", file=sys.stderr, flush=True)
            last_frame, last_change, warned = frame, now, False
        elif elapsed >= timeout:
            st["stalled"] = True
            core.cmd(m64run.CMD_STOP)
            return
        elif paced_movie and elapsed >= 10 and not warned:
            print(f"orarun: no new rendered frame for {elapsed:.0f} seconds at callback {frame}. "
                  f"The emulator is still running. Waiting up to {timeout} seconds from the last frame.",
                  file=sys.stderr, flush=True)
            warned = True


def main(argv=None, movie_seed=None, guest_input=None, *, movie_observer=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("rom")
    ap.add_argument("--m64p", default="/opt/m64p")
    ap.add_argument("--low-level", action="store_true", help="run the original graphics and audio microcode for output capture")
    ap.add_argument("--frames", type=int, required=True)
    ap.add_argument("--out", default=".")
    ap.add_argument("--poke", action="append", default=[], help="ADDR=VALUE: 16-bit write at boot and on every VI")
    ap.add_argument("--build-stamp", type=Path, help="stamp.json of the selected normal-route build")
    ap.add_argument("--gen", type=Path, help="gen.json that describes the loaded state table")
    ap.add_argument("--route", help="a normal-boot recipe")
    ap.add_argument("--hold", action="append", default=[], help="FIRST-LAST:BUTTON")
    ap.add_argument("--emumode", type=int, default=2, help="0 pure interpreter, 1 cached interpreter, 2 dynarec")
    ap.add_argument("--randomize-interrupt", type=int, default=0, help="the core's RandomizeInterrupt (0: off)")
    ap.add_argument("--stall", type=int, help="seconds without a rendered callback before stopping (paced movies: 150, other runs: 60)")
    ap.add_argument("--no-drain", action="store_true", help="a test of the overflow path: never drain the ring")
    ap.add_argument("--replay", help="a recording to replay (README.md, \"Replay\")")
    movie_mode = ap.add_mutually_exclusive_group()
    movie_mode.add_argument("--movie-record", action="store_true", help="record live SDL controller polls")
    movie_mode.add_argument("--movie-replay", type=Path, help="replay a poll movie from its starting EEPROM")
    ap.add_argument("--controller", type=int, action="append", default=[],
                    help="SDL device index for recording; once for each port, in port order (port 1 first)")
    ap.add_argument("--load", action="append", required=True,
                    help="ADDR:FILE: big-endian bytes to write at ADDR (oracle.py check, BUILD/load/)")
    ap.add_argument("--guard", help="the game's memory layout addresses (oracle.py check, BUILD/load/guard.json)")
    ap.add_argument("--dump", action="append", default=[],
                    help="FRAME:FILE: write the lower 4 MB of RAM (big-endian words) to FILE at frame FRAME, to find "
                         "the state that an input feeds (README.md, \"Choosing state\"). Game data: never commit it")
    a = ap.parse_args(argv)
    if movie_observer is not None and (a.movie_replay is None or guest_input is not None):
        ap.error("a movie observer requires controller movie replay")
    requested_frames = a.frames
    movie_mode = a.movie_record or a.movie_replay is not None
    paced_movie = movie_mode and movie_observer is None
    try:
        a.hold, a.poke, recipe_digest = boot_inputs(a.route, a.hold, a.poke)
        recipe = route.recording_recipe(a.route) if a.route else None
        if recipe is not None and route.recipe_sha256(recipe) != recipe_digest:
            raise ValueError("recipe changed while preparing the run")
        movie_recipe = recipe is not None and recipe["version"] == 2
        if movie_mode != movie_recipe:
            raise ValueError("a controller movie requires a movie route and vice versa")
        if movie_mode and (a.replay or not a.low_level or a.randomize_interrupt or a.no_drain):
            raise ValueError("controller movies require ordinary low-level capture without randomized interrupts")
    except (OSError, ValueError) as error:
        ap.error(str(error))
    a.poke.append("0x80400220=0x%04X" % (0x5250 if a.replay else 0x5243))  # the mode (oracle.c, dyn_orInit)
    image_crcs = {}
    images = []  # (address, the big-endian words) of each --load file
    for spec in a.load:
        addr, path = spec.split(":", 1)
        addr = int(addr, 0)
        if addr not in LOADS:
            raise SystemExit("--load: 0x%08X is not one of the places of oracle.c" % addr)
        data = open(path, "rb").read()
        image_crcs[addr] = zlib.crc32(data)
        data += bytes(-len(data) % 4)
        images.append((addr, struct.unpack(">%dI" % (len(data) // 4), data)))
    if recipe_digest is not None and (set(image_crcs) != set(LOADS) or len(images) != len(LOADS)):
        ap.error("normal boot requires exactly the trace code and state table loads")
    START[1] = list(images)
    guard = json.load(open(a.guard)) if a.guard else {}

    build_inputs = {}
    stamp = gen = None
    if recipe_digest is not None:
        if not a.build_stamp or not a.gen:
            ap.error("normal boot requires --build-stamp and --gen")
        stamp_data, gen_data = a.build_stamp.read_bytes(), a.gen.read_bytes()
        stamp, gen = json.loads(stamp_data), json.loads(gen_data)
        build_inputs = {"build_stamp_sha256": hashlib.sha256(stamp_data).hexdigest(),
                        "gen_sha256": hashlib.sha256(gen_data).hexdigest()}
    rom = Path(a.rom).read_bytes()
    movie = pad = None
    pads = []
    if movie_mode:
        try:
            identity = live_movie.reference_identity(Path(a.m64p), rom, stamp_data, gen_data, a.emumode)
            if a.movie_record:
                parent = recipe["start"].get("parent_movie_sha256")
                seed = movie_seed if movie_seed is not None else b"\xff" * 2048
                route.verify_seed(recipe, seed)
                if parent is not None and movie_seed is None:
                    raise ValueError("session recording requires its verified initial EEPROM")
                movie = live_movie.Movie(identity, parent, seed, recipe["port_mask"])
                if guest_input is None:
                    if live_movie.port_mask_for(len(a.controller or [None])) != movie.port_mask:
                        raise ValueError("the recipe's port mask differs from the number of controllers")
                    pads, names = live_movie.open_pads(a.controller)
                    pad = pads[0]
                    for port, name in enumerate(names, 1):
                        print(f"orarun: recording {name} on physical port {port}", flush=True)
                elif movie.port_mask != live_movie.PORT_MASK:
                    raise ValueError("native game reads drive physical port 1 only")
            else:
                if movie_observer is not None:
                    stock_m64p, core_sha256 = movie_observer
                    stock = live_movie.reference_identity(stock_m64p, rom, stamp_data, gen_data, a.emumode)
                    expected_files = dict(stock["emulator_files"], **{"libmupen64plus.so.2": core_sha256})
                    if identity == stock or identity != dict(stock, emulator_files=expected_files):
                        raise ValueError("observer runtime must differ only by its pinned core")
                    identity = stock
                movie = live_movie.Movie.load(a.movie_replay, identity)
                if movie.port_mask != recipe["port_mask"]:
                    raise ValueError("movie and recipe port masks differ")
                route.verify_seed(recipe, movie.seed)
                if movie.parent != recipe["start"].get("parent_movie_sha256"):
                    raise ValueError("movie and recipe parent differ")
                a.frames = movie.end["rendered_callback"]
        except (OSError, ValueError) as error:
            ap.error(str(error))
    replay = None
    if a.replay:
        data = open(a.replay, "rb").read()
        selected = route.recording_recipe(a.route) if a.route else None
        if selected is not None and route.recipe_sha256(selected) != recipe_digest:
            ap.error("recipe changed while preparing replay")
        try:
            _, records = route.replay_source(data, selected, Path(a.replay).with_suffix(".manifest.json"),
                                             zlib.crc32(rom), image_crcs.get(LOADS[0]), image_crcs.get(LOADS[1]),
                                             stamp, gen)
        except (OSError, ValueError, orc.FormatError) as error:
            ap.error(str(error))
        replay = {"crc": zlib.crc32(data), "words": orc.input_words(records)}
        del records, data
        if len(replay["words"]) > IN_WORDS:
            raise SystemExit("the replay input is %d words, the game has room for %d"
                             % (len(replay["words"]), IN_WORDS))

    os.makedirs(a.out, exist_ok=True)
    cfg = tempfile.mkdtemp(prefix="orarun-cfg-")
    save = tempfile.mkdtemp(prefix="orarun-save-")
    if recipe_digest is not None:
        seed_eeprom(save, movie.seed if movie is not None else b"\xff" * 2048)
    datadir, retail_keys = data_dir(a.m64p, rom)
    core = Core(a.m64p, cfg, datadir)
    core.set("Core", "R4300Emulator", a.emumode)
    core.set("Core", "RandomizeInterrupt", bool(a.randomize_interrupt))
    core.set("Core", "SaveSRAMPath", save)
    core.set("Core", "SaveStatePath", save)
    core.set("Core", "OnScreenDisplay", False)
    core.set("Core", "DisableExtraMem", False)  # 8 MB: the game uses 4 MB, the ring is above it
    core.set("Video-General", "ScreenWidth", 320)
    core.set("Video-General", "ScreenHeight", 240)
    core.set("Video-General", "Fullscreen", False)
    if movie_mode:
        core.set("Video-General", "ScreenWidth", 876)
        core.set("Video-General", "ScreenHeight", 648)
        if a.movie_record:
            core.set("CoreEvents", "Kbd Mapping Stop", 0)  # take Escape at the next rendered callback

    buf = C.create_string_buffer(rom, len(rom))
    rc = core.cmd(m64run.CMD_ROM_OPEN, len(rom), buf)
    if rc:
        raise SystemExit("ROM_OPEN: " + m64run.err(rc))
    rs = RomSettings()
    rc = core.cmd(CMD_ROM_GET_SETTINGS, C.sizeof(rs), C.byref(rs))
    if rc:
        raise SystemExit("ROM_GET_SETTINGS: " + m64run.err(rc))
    print("orarun: ROM settings: %s, save type %d (%s), players %d, rumble %d, CountPerOp %d, SiDmaDuration %d; "
          "retail keys %s" % (rs.goodname.decode(errors="replace"), rs.savetype,
                              orc.SAVE_TYPES.get(rs.savetype, "?"), rs.players, rs.rumble, rs.countperop,
                              rs.sidmaduration, " ".join(retail_keys)))
    if rs.savetype != SAVE_EEPROM_16K:
        raise SystemExit("the core gives the test ROM save type %d, not EEPROM 16K as the retail ROM" % rs.savetype)
    if a.poke:
        codes = []
        for p in a.poke:
            addr, val = (int(x, 0) for x in p.split("="))
            codes.append(m64run.Cheat(0xF1000000 | (addr & 0xFFFFFF), val & 0xFFFF))
            codes.append(m64run.Cheat(0x81000000 | (addr & 0xFFFFFF), val & 0xFFFF))
        arr = (m64run.Cheat * len(codes))(*codes)
        rc = core.lib.CoreAddCheat(b"oracle", arr, len(codes))
        if rc:
            raise SystemExit("CoreAddCheat: " + m64run.err(rc))
    if a.low_level:
        for key, value in {"Parallel": False, "NumWorkers": 1, "BusyLoop": False, "ViMode": 1,
                           "ViInterpolation": 0, "ViVsync": False, "DpCompat": 2}.items():
            core.set("Video-AngrylionPlus", key, value)
        core.set("rsp-cxd4", "Version", 1.0)
        for key in ("DisplayListToGraphicsPlugin", "AudioListToAudioPlugin",
                    "WaitForCPUHost", "SupportCPUSemaphoreLock"):
            core.set("rsp-cxd4", key, False)
    gfx_plugin = "mupen64plus-video-angrylion-plus.so" if a.low_level else "mupen64plus-video-rice.so"
    core.attach(a.m64p, gfx_plugin, m64run.PLUGIN_GFX)
    K = m64run.KEYS
    if movie_mode:
        def guest_sample():
            drain(core.rdram())
            return guest_input.physical_request(len(movie.polls) + 1, st["last"])

        sample_pad = [p.sample for p in pads] if pads else None
        if guest_input is not None:
            sample_pad = guest_sample
        bridge = live_movie.InputBridge(Path(a.m64p) / "movie-input.so", movie, sample_pad)
        core.attach(a.m64p, "mupen64plus-audio-sdl.so", PLUGIN_AUDIO)
        if movie_observer is not None:
            core.set("Audio-SDL", "AUDIO_SYNC", False)
        core.attach(a.m64p, "movie-input.so", m64run.PLUGIN_INPUT)
    else:
        attach_keyboard(core, a.m64p, K)
    rsp_plugin = "mupen64plus-rsp-cxd4.so" if a.low_level else "mupen64plus-rsp-hle.so"
    core.attach(a.m64p, rsp_plugin, m64run.PLUGIN_RSP)

    events = {}
    for h in a.hold:
        rng, button = h.split(":")
        first, last = (int(x) for x in rng.split("-"))
        events.setdefault(first, []).append((m64run.CMD_SEND_SDL_KEYDOWN, K[button.upper()][1]))
        events.setdefault(last, []).append((m64run.CMD_SEND_SDL_KEYUP, K[button.upper()][1]))

    st = {"last": 0, "status": 3, "finished": False, "drained": 0, "maxchunk": 0}
    stream = open(os.path.join(a.out, "stream.bin"), "wb")
    stream_hash = hashlib.sha256() if recipe_digest is not None else None
    game_input_kinds = set()

    def word(words, addr):
        return words[(addr & 0x1FFFFFFF) >> 2]

    def check_ram(words):
        """The first reason why the upper RAM of the oracle is not safe, or None: a loaded image that is not in the
        RAM as written, the game's memory reaching above 0x80400000, or a part of tools/dyntrace in use whose
        places are the oracle's (README.md, "The trace code", the memory guard)."""
        for addr, img in images:
            base = (addr & 0x1FFFFFFF) >> 2
            if tuple(words[base:base + len(img)]) != img:
                k = next(i for i in range(len(img)) if words[base + i] != img[i])
                return ("the RAM at 0x%08X is 0x%08X, the loaded image has 0x%08X: something overwrote the trace "
                        "code, its entry word or the state table" % (addr + 4 * k, words[base + k], img[k]))
        if "gExpansionPak" in guard:
            at = guard["gExpansionPak"]
            if (word(words, at & ~3) >> (24 - 8 * (at & 3))) & 0xFF:
                return "gExpansionPak is set: the game's heap and RDP buffer then use the upper RAM"
        for name in ("gHeapEnd", "gRdpOutputBufferEnd", "gDecompressWork"):
            if name in guard and word(words, guard[name]) > 0x80400000:
                return "%s is 0x%08X, above 0x80400000: the game uses the upper RAM" % (name, word(words, guard[name]))
        if word(words, 0x80400008) or word(words, 0x80400020) or word(words, 0x804000A0):
            return ("tools/dyntrace's entry-hook slots, dyn_log ring or distinct-event table are in use: they share "
                    "places with the trace code and the replay input")
        return None

    def drain(words):
        """Copies the committed records [read offset, write offset) of the ring to the stream."""
        rd, wr = word(words, HDR + 8), word(words, HDR + 4)
        if wr - rd > RING_SIZE:
            raise RuntimeError("ring offsets out of order: read 0x%X, write 0x%X" % (rd, wr))
        base = (RING & 0x1FFFFFFF) >> 2
        out = []
        off = rd
        while off != wr:
            i = (off & (RING_SIZE - 1)) >> 2
            n = min((wr - off) >> 2, (RING_SIZE >> 2) - i)
            out.extend(words[base + i:base + i + n])
            off += n * 4
        if out:
            if pad is not None and len(game_input_kinds) < 2:
                # A recording needs at least one main-thread PADS and STATE record.
                for kind, thread, _ in orc.split_stream(out, len(gen["state"])):
                    if thread == orc.MAIN_THREAD and kind in (orc.PADS, orc.STATE):
                        game_input_kinds.add(kind)
            if guest_input is not None:
                guest_input.observe(out)
            chunk = struct.pack("<%dI" % len(out), *out)
            stream.write(chunk)
            if stream_hash is not None:
                stream_hash.update(chunk)
        words[((HDR + 8) & 0x1FFFFFFF) >> 2] = wr
        st["drained"] += wr - rd
        st["maxchunk"] = max(st["maxchunk"], wr - rd)

    @m64run.FRAMEFUNC
    def on_frame(n):
        if st["finished"]:
            return
        if st["last"] == 0 and not paced_movie:
            off = C.c_int(0)  # run as fast as the host can
            core.cmd(m64run.CMD_CORE_STATE_SET, m64run.CORE_SPEED_LIMITER, C.byref(off))
        st["last"] = n
        words = core.rdram()
        if words is None:
            return
        try:
            if not a.no_drain:
                drain(words)
            bad = check_ram(words)
            if bad:
                st["status"] = 3
                st["error"] = bad
                st["finished"] = True
                core.cmd(m64run.CMD_STOP)
                return
            err = word(words, HDR + 0x34)
            if err:  # the replay's first error: the game stopped reading the input
                # the end of the input (an input read after the last record) is the end of a complete replay
                done = err & 0xF00 == 0x200 and word(words, HDR + 0x38) == len(replay["words"])
                st["status"] = 0 if done else 4
                st["finished"] = True
                core.cmd(m64run.CMD_STOP)
                return
            if word(words, HDR + 0x0C):  # the game dropped a record: the recording is incomplete
                st["status"] = 1
                st["finished"] = True
                core.cmd(m64run.CMD_STOP)
                return
            if movie_mode and bridge.error is not None:
                st.update(status=3, error=bridge.error, finished=True)
                core.cmd(m64run.CMD_STOP)
                return
            detached = pad is not None and bridge.disconnect is not None
            if pad is not None and not detached and n > 0 and movie.polls and len(game_input_kinds) == 2:
                movie.mark_boundary(n)
            stopped = n > 0 and pad is not None and (st.get("stop_requested") or pad.escape())
            if detached:
                # Near boot, the first rendered callback can precede the records needed to verify a movie.
                stopped = n > 0 and len(game_input_kinds) == 2
                if n >= a.frames and not stopped:
                    raise ValueError("controller disconnected before the first complete game boundary")
            if guest_input is not None and n > 0:
                stopped = guest_input.done
            if n >= a.frames or stopped:  # all successful movie endpoints are rendered callbacks
                st["status"] = 4 if replay else 0  # a replay ends with its input, not here
                st["finished"] = True
                st["end_reason"] = "stop" if stopped else "limit"
                core.cmd(m64run.CMD_STOP)
                return
        except BaseException as e:  # an exception in a ctypes callback is otherwise only printed
            st["error"] = repr(e)
            st["finished"] = True
            core.cmd(m64run.CMD_STOP)
            return
        for c, key in events.get(n, ()):
            core.cmd(c, key)
        for d in a.dump:
            if int(d.split(":", 1)[0]) == n:
                with open(d.split(":", 1)[1], "wb") as f:
                    f.write(struct.pack(">%dI" % 0x100000, *words[:0x100000]))
        words[(FRAME_WORD & 0x1FFFFFFF) >> 2] = n

    core.cmd(m64run.CMD_SET_FRAME_CALLBACK, 0, C.cast(on_frame, C.c_void_p))

    threading.Thread(target=render_watchdog, args=(st, core, paced_movie, a.stall), daemon=True).start()

    def loader():  # replay: waits for the game in dyn_orInit, then writes the input and 'LOAD'
        while not st.get("done"):
            words = core.rdram()
            if words is not None and word(words, HDR + 0x24) == 1:
                base = (IN_BASE & 0x1FFFFFFF) >> 2
                n = len(replay["words"])
                words[base:base + n] = replay["words"]
                words[((HDR + 0x28) & 0x1FFFFFFF) >> 2] = n
                words[((HDR + 0x2C) & 0x1FFFFFFF) >> 2] = 0x4C4F4144
                st["loaded"] = time.time()
                return
            time.sleep(0.001)
    if replay:
        threading.Thread(target=loader, daemon=True).start()
    t0 = time.time()
    prior_handler = None
    if a.movie_record and guest_input is None:
        def request_stop(signum, frame):
            st["stop_requested"] = True

        prior_handler = signal.signal(signal.SIGINT, request_stop)
        print("orarun: press Escape or Ctrl+C to save and stop", flush=True)
    try:
        rc = core.cmd(m64run.CMD_EXECUTE)
    finally:
        if prior_handler is not None:
            signal.signal(signal.SIGINT, prior_handler)
        for p in pads:
            p.close()
    st["done"] = True
    stream.close()
    if rc and st["status"] == 0:
        st["status"] = 3
        st["error"] = "emulator stopped with " + m64run.err(rc)
    if st.get("stalled") and not st["finished"]:
        st["status"] = 2
    elif movie_mode and not st["finished"]:
        st["error"] = "emulator quit before a movie endpoint. Use Escape or Ctrl+C to save a recording"
    words = core.rdram()
    hdr = (lambda off: word(words, HDR + off)) if words is not None else (lambda off: 0)
    code_crc = 0
    if words is not None:
        bad = check_ram(words)
        if replay and not bad and st.get("loaded"):
            base = (IN_BASE & 0x1FFFFFFF) >> 2
            if list(words[base:base + len(replay["words"])]) != replay["words"]:
                bad = "the replay input in the RAM is not the input that was loaded: something overwrote it"
        if bad and not st.get("error"):
            st["status"] = 3
            st["error"] = bad
        for addr, img in images:
            if addr == 0x80410000:  # the trace code as it is in the RAM now (the header's code_crc)
                base = (addr & 0x1FFFFFFF) >> 2
                code_crc = zlib.crc32(struct.pack(">%dI" % len(img), *words[base:base + len(img)]))
    recovery = None
    if (st["status"] == 2 and pad is not None and not rc and not st.get("error") and words is not None
            and bridge.error is None and bridge.disconnect is None
            and not any(hdr(off) for off in (0x0C, 0x34, 0x74, 0x78))):
        try:
            recovery = movie.save_recovery(Path(a.out) / live_movie.RECOVERY_MOVIE, requested_frames)
        except (OSError, ValueError) as error:
            st["error"] = f"could not save the controller prefix: {error}"
    core.cmd(m64run.CMD_ROM_CLOSE)
    if movie_mode and st["status"] == 0 and bridge.error is not None:
        st.update(status=3, error=bridge.error)
    if movie_mode and st["status"] == 0:
        try:
            if a.movie_record:
                movie.save(Path(a.out) / "movie.json", st["last"], st["end_reason"], requested_frames)
            else:
                movie.check_end(st["last"])
            shutil.copyfile(Path(save) / (ORACLE_GOODNAME + ".eep"), Path(a.out) / "final.eep")
        except (OSError, ValueError) as e:
            st["status"] = 3
            st["error"] = str(e)
    shutil.rmtree(save, ignore_errors=True)
    shutil.rmtree(cfg, ignore_errors=True)
    shutil.rmtree(datadir, ignore_errors=True)
    info = {"frames_run": st["last"], "status": st["status"], "drops": hdr(0x0C), "emumode": a.emumode,
            "randomize_interrupt": a.randomize_interrupt, "bytes": st["drained"], "max_drain": st["maxchunk"],
            "error": st.get("error", ""), "save_type": rs.savetype, "count_per_op": rs.countperop,
            "rdram_bytes": m64run.RDRAM_SIZE, "sched_inframe_writes": hdr(0x3C), "unhooked_init_calls": hdr(0x40),
            "mode": 1 if replay else 0, "replay_of_crc": replay["crc"] if replay else 0,
            "replay_error": hdr(0x34), "replay_error_at": hdr(0x38),
            "replay_input_words": len(replay["words"]) if replay else 0, "replay_input_read": hdr(0x30),
            "heap_alloc_failures": hdr(0x74), "sound_alloc_failures": hdr(0x78), "code_crc": code_crc}
    if recipe_digest is not None:
        info.update(recipe_sha256=recipe_digest, rom_crc=zlib.crc32(rom), state_table_crc=image_crcs[LOADS[1]],
                    stream_sha256=stream_hash.hexdigest(), **build_inputs)
    if movie_mode:
        info.update(movie_polls=len(movie.polls) if a.movie_record else movie.cursor,
                    movie_end_reason=st.get("end_reason", "error"))
        if recovery is not None:
            info["movie_recovery"] = dict(recovery, file=live_movie.RECOVERY_MOVIE)
        if bridge.disconnect is not None:
            info["controller_disconnect"] = bridge.disconnect
            where = (f"port {bridge.disconnect['physical_port']} " if "physical_port" in bridge.disconnect
                     else "")
            print(f"orarun: {where}controller disconnected at physical poll "
                  f"{bridge.disconnect['first_physical_poll']}; recorded "
                  f"{bridge.disconnect['neutral_controller_polls']} neutral controller polls before stopping",
                  flush=True)
    with open(os.path.join(a.out, "run.json"), "w") as f:
        json.dump(info, f, indent=1)
    print("orarun: stopped at frame %d after %.1f s (EXECUTE: %s): %s, %d bytes, largest drain %d bytes%s" % (
        st["last"], time.time() - t0, m64run.err(rc), {0: "complete", 1: "RING OVERFLOW", 2: "STALLED",
                                                        3: "ERROR", 4: "REPLAY ERROR"}[st["status"]],
        st["drained"], st["maxchunk"], " " + info["error"] if info["error"] else ""))
    return 0 if st["status"] == 0 else 3


if __name__ == "__main__":
    sys.exit(main())
