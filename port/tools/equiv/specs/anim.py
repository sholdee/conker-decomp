"""anim_buildBoneMatrices with anim_decodeChannel and anim_halfAngleTerms (conker/src/game/Anim/BoneMatrices/
bonematrices.s, game/Anim/BoneMtxEval/bonemtxeval.s) and its entry anim_copyRootMtx (BoneMtxState/bonemtxstate.s),
against port/src/asm/bonematrices.c.

Each case builds an AnimInstance (the playback fields and both raw headers), one or two buffers of frame data
(random bytes), the bone records (bytes, then three floats), a transform, a pool of matrices, a list of changes up
to 0x1000, a remap (NULL in half the cases) and the routine's globals. The header's flags choose the paths:
translations (0x80), root motion (0x40), the mod angle (0x20) and the second decode of the same frame (0x10); a
blendTimer above 0 decodes the previous animation too. Bit counts reach past 64 bits, so the bit buffers reload.
Some frames are at or past the last frame, and some frame steps make the frame number wrap. About 1 case in 15 has
a trap float in the transform, a bone offset or a frame number. 1 case in 30 has no AnimInstance
(anim_copyRootMtx), and 1 in 30 has no frame data with a cleared header, as actor_stopAnim leaves it.

The handlers of the remap are C functions. Their model (callees.py, `anim handlers`) logs the call and writes a
scripted float into the translation row of a scripted slot, so that the order of the calls and the reads of the
parents shows. The original's paths that no input reaches are listed in UNREACHABLE.
"""
from gen import FLOAT_EDGES, f2b, floats, words_be
from harness import Case, Region, Spec
from specs.rayworld import TRAP_FLOATS
import callees
import re
import struct
from pathlib import Path


def _sine_table():
    """gQuarterSineTableStart (0) and gQuarterSineTable: the words that the original reads, in .text of
    triboxface.s, from its .float lines (the interpreter loads only code there). The C has its own copy."""
    text = (Path(__file__).resolve().parents[4] / "conker/src/game/Math/TriBoxFace/triboxface.s").read_text()
    vals = [0.0]
    for line in text[text.index("glabel gQuarterSineTable"):].splitlines()[1:]:
        m = re.match(r"\s*\.float\s+(.*)", line)
        if not m:
            break
        vals += [float(v) for v in m.group(1).split(",")]
    assert len(vals) == 513
    return b"".join(struct.pack(">f", v) for v in vals)


SINE = _sine_table()

ANIM, FRAMES, FRAMES2, BONES, MTX, XFORM, MODS, REMAP, CURSOR = (0x80700000, 0x80701000, 0x80702000, 0x80703000,
                                                                 0x80704000, 0x80706000, 0x80706100, 0x80706200,
                                                                 0x80706300)
STACK = 0x803F0000
# frameRom of a loaded channel: the original does not read it. The C reads it for its named stop
FRAME_ROM = 0x00100000
HANDLERS = ["func_15036CE8", "aim_updateByType", "func_1503A60C", "aim_widenMouse", "func_1503A7F0"]
# Globals that the routine writes and the caller reads, compared
OUT_GLOBALS = ["gAnimMtxCursor", "gAnimMtxCursorPtr", "gAnimBoneTable", "gAnimChannelOffset", "gAnimRootMotion",
               "gAnimRootMotionEnd", "gAnimRootMotionCur", "gAnimRootMotionAtEnd", "gAnimQuatLerpNext",
               "gAnimModAngle", "gAnimQuatLerpFrac"]
# Globals that hold addresses of the original's stack: its own working memory, not compared
SCRATCH_GLOBALS = ["gAnimChannelTranslations", "gAnimTranslationCursor", "gAnimChannelScales", "gAnimBoneAngles",
                   "gAnimBoneScales", "gAnimBoneTranslations"]
# anim_decodeChannel's offsets that no path reaches: .L150A9538 (the parent kept in registers: $s6 is -1 at each
# test, func_150A96DC) and the `jr $s1` of a handler with the flag 0 (every entry of the table has the flag 1).
UNREACHABLE = {"anim_decodeChannel": tuple(range(0xB20, 0xB54, 4)) + (0xF64,)}


def header(rnd, nch, cleared=False):
    """A raw animation header of 0x1D0 bytes (big-endian): returns (bytes, the bits of one frame)."""
    h = bytearray(rnd.randrange(256) for _ in range(0x1D0))
    h[1] = nch
    if cleared:
        h = bytearray(0x1D0)
        h[1] = nch
        return bytes(h), 0
    wide = rnd.random() < 0.3
    nib = lambda: rnd.choice([0, 0, 1, 4, 8, 12, 15] if not wide else [15, 14, 13])  # noqa: E731
    h[6] = nib() << 4 | nib()
    flags = rnd.choice([0, 0x80, 0x40, 0x20, 0x10]) | (rnd.randrange(16) << 4 if rnd.random() < 0.4 else 0)
    h[7] = (flags & 0xF0) | nib()
    h[8] = rnd.choice([0, 0, 1, 3, 9, 255])
    if rnd.random() < 0.3:  # the end of the root motion: often 0 (no root motion after all)
        h[0xA], h[0xB] = 0, rnd.choice([0, 0, 5])
    p = 0xA + (2 if h[7] & 0x40 else 0) + (2 if h[7] & 0x20 else 0)
    bits = (h[6] >> 4) + (h[6] & 0xF) + (h[7] & 0xF)
    if h[7] & 0x80:
        p += ((nch - 1 + 15) >> 4) << 1
    exact = not wide and rnd.random() < 0.25  # whole quarter turns and no bits: orthogonal quaternions, sines of 0
    for _ in range((nch - 1) * 3):
        d = rnd.randrange(0x10000)
        if rnd.random() < 0.5:
            d &= ~0x10
        n = rnd.choice([0, 0, 3, 7, 11, 15, 15]) if not wide else 15
        if exact:
            d, n = rnd.choice([0, 0, 0x8000, 0x4000, 0xC000]) | (d & 0x10), 0
        d = (d & 0xFFF0) | n
        h[p], h[p + 1] = d >> 8, d & 0xFF
        bits += n
        p += 2
        if d & 0x10:
            s = (rnd.randrange(0x10000) & 0xFFF0) | rnd.choice([0, 2, 9, 15])
            if rnd.random() < 0.2:
                s = rnd.choice([0, 0x4000, 0x8000])
            h[p], h[p + 1] = s >> 8, s & 0xFF
            bits += s & 0xF
            p += 2
        assert p + 8 <= 0x1D0
    ntrans = 0
    if h[7] & 0x80:
        mp = 0xA + (2 if h[7] & 0x40 else 0) + (2 if h[7] & 0x20 else 0)
        ntrans = sum(bin(h[mp + i]).count("1") for i in range(8))
    if h[5] == 0 and ntrans * 48 + bits:
        # The frame size covers the bits. With size 0, actor_loadAnimFrames loads nothing, and a decode that takes
        # bits stops by name
        h[5] = 1
    return bytes(h), ntrans * 48 + bits


def mods(rnd, nch):
    ws = []
    for _ in range(rnd.choice([0, 0, 1, 2, 4])):
        off = 2 * rnd.randrange((nch - 1) * 3)
        ident = off if rnd.random() < 0.5 else 0x800 | off
        ws += [ident, rnd.choice([rnd.randrange(0x10000), 0x4000, 0x2000, 0xFFFF])]
    return ws + [0x1000, rnd.randrange(0x10000)]


def cases(rnd, count):
    for _ in range(1500 * count):
        trap = rnd.random() < 1 / 15
        nparts = rnd.choice([1, 2, 3, 5, 8, 12, 20, 30])
        nch = nparts + 1 + rnd.choice([0, 0, 0, 1, 3])
        kind = rnd.random()
        no_anim, stopped = kind < 1 / 30, 1 / 30 <= kind < 2 / 30
        h0, bits0 = header(rnd, nch, stopped)
        h1, bits1 = header(rnd, nch)
        flen = max(bits0, bits1) // 8 + 16
        step = rnd.choice([0, flen // 2, min(flen, 255), rnd.randrange(256)])
        fdata = bytes(rnd.randrange(256) for _ in range(step + flen + 16))
        fdata2 = bytes(rnd.randrange(256) for _ in range(256 + flen + 16))
        numf = [float(rnd.choice([0, 1, 2, 10, 33, 100])) for _ in range(2)]
        frame = [rnd.choice([0.0, nf - 1, nf - 0.5, nf, nf + 3, -0.5, -3.0]) if rnd.random() < 0.3
                 else rnd.uniform(0, nf) for nf in numf]
        fw = [f2b(x) for x in frame + numf]
        if trap and rnd.random() < 0.3:
            fw[rnd.randrange(4)] = rnd.choice(TRAP_FLOATS)
        blend = rnd.choice([0, 0, -5, rnd.randrange(1, 0x400), 0x3FF])
        anim = (words_be([0, rnd.randrange(1 << 32)]) + words_be([fw[0], fw[1], f2b(1.0), f2b(1.0), fw[2], fw[3],
                                                                   0, 0, 0 if stopped else FRAME_ROM, FRAME_ROM])
                + words_be([0 if stopped else FRAMES, FRAMES2])
                + bytes([0 if stopped else step & 0xFF, rnd.randrange(256)])
                + (0x10).to_bytes(2, "big") + (blend & 0xFFFF).to_bytes(2, "big") + b"\0\0" + h0 + h1)
        nslots = nparts + rnd.choice([0, 0, 2])
        slots = rnd.sample(range(nslots), nparts)
        bones = b""
        for i in range(nparts):
            parent = rnd.choice(slots[:i]) if i and rnd.random() < 0.9 else rnd.randrange(nslots)
            off = floats(rnd, 3, 0.3 if trap else 0.0, -50.0, 50.0)
            bones += bytes([parent, slots[i], rnd.randrange(nch - 1), rnd.randrange(256)]) + words_be(off)
        xform = floats(rnd, 16, 0.3 if trap else 0.0, -2.0, 2.0)
        mtx = words_be(floats(rnd, 16 * nslots, 0.0, -2.0, 2.0))
        remap = None
        calls = 0
        if rnd.random() < 0.5:
            remap = bytes(rnd.choice([0, 0, 0, 1, 2, 3, 4, 5]) for _ in range(nslots))
            calls = sum(1 for i in range(nparts) if remap[0 if i == 0 else slots[i]])
        results = []
        for _ in range(calls):
            results += [rnd.choice([0xFF, rnd.randrange(nslots)]), f2b(rnd.uniform(-10, 10))]
        regions = [Region(anim, addr=ANIM, layout=[("w", 1), ("h", 2), ("w", 12), ("b", 2), ("h", 2), ("b", None)]),
                   Region(fdata, addr=FRAMES, layout="b"), Region(fdata2, addr=FRAMES2, layout="b"),
                   Region(bones, addr=BONES, layout=[("b", 4), ("w", 3)] * nparts),
                   Region(words_be(xform), addr=XFORM), Region(mtx, addr=MTX, out=True),
                   Region(words_be([MTX]), addr=CURSOR, out=True),
                   Region(words_be([w << 16 | v for w, v in zip(*[iter(mods(rnd, nch))] * 2)]), addr=MODS,
                          layout="h"),
                   # the original's work area below its stack pointer: read before it is written only when there
                   # is no frame data (it reads 8 bytes of the angles, which no bit uses)
                   Region(bytes(0x60 + 0x100 + 36 * nch + 16), addr=STACK - (0x60 + 0x100 + 36 * nch + 16),
                          scratch=True)]
        regions.append(Region(SINE, name="gQuarterSineTableStart", scratch=True))
        if remap is not None:
            regions.append(Region(remap, addr=REMAP, layout="b"))
        for name in OUT_GLOBALS:
            regions.append(Region(words_be([rnd.randrange(1 << 32)]), name=name, out=True))
        for name in SCRATCH_GLOBALS:
            regions.append(Region(words_be([0]), name=name, scratch=True))
        regions += callees.regions(results, calls * 2)
        scale = rnd.choice([0, rnd.randrange(-300, 300), 0x7FFF])
        yield Case([CURSOR, XFORM, 0 if no_anim else ANIM, BONES, nparts, MODS, 0 if remap is None else REMAP,
                    scale & 0xFFFFFFFF], regions)


SPECS = [Spec("anim_buildBoneMatrices", ["i"] * 8, "v", cases,
              cover=["anim_buildBoneMatrices", "anim_halfAngleTerms", "anim_decodeChannel", "anim_copyRootMtx"],
              cover_end={"anim_buildBoneMatrices": ("anim_halfAngleTerms", 0),
                         "anim_halfAngleTerms": ("anim_decodeChannel", 0),
                         "anim_decodeChannel": ("anim_decodeChannel", 0xF6C),
                         "anim_copyRootMtx": ("anim_buildBoneMatrices", 0)},
              unreachable=UNREACHABLE, callees=HANDLERS)]
