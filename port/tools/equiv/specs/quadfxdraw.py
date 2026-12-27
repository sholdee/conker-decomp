"""The US QuadFx draw callback. Compare both vertex buffers, caches, display list, return and ordered calls."""
import callees
from fpu import f2b
from gen import words_be
from harness import Case, Region, Spec
from mips import sx32

FX, DL, DESC = 0x80710000, 0x80720000, 0x80730000
# View 0 spans two reference counts.
VIEWS = [("gParticleModelUseCounts", 0x178, "h"), ("gObjectLists", 0x130, "w"),
         ("gSpriteTypeFrames", 0x4a8, "w")]


def half(value):
    return (value & 0xffff).to_bytes(2, "big")


def case(rnd, flags, view, hidden, frame, angles, buffer, y, cache, table=False, trap=None,
         static_index=None, control=False, mode_miss=False):
    width, height, x, z = [rnd.choice([-32768, -1, 0, 1, 32767, rnd.randint(-2048, 2048)]) for _ in range(4)]
    alpha, index = rnd.randrange(256), rnd.choice([0, 3, 15, 69])
    # Payload after the two sets of Vtx. Callback storage and lifetime fields carry unrelated values.
    data = bytearray(rnd.randbytes(0x28))
    for offset, value in [(8, frame), (12, x), (14, y), (16, z), (18, width), (20, height),
                          (24, flags), (28, angles[0]), (30, angles[1])]:
        data[offset:offset + 2] = half(value)
    data[32], data[36] = index, alpha
    frame_key = (frame & 0xffffffff) >> 8
    asset = rnd.choice([0, 37, -2, 0x80001000])
    if static_index is not None:
        asset, index = 0x80090538, static_index
        data[32] = index
    if control:
        data[20:22] = half(0)
        asset = 37
    if hidden and (flags & 0x8000):
        # The branch delay slot loads this byte. A hidden effect can return with no live texture.
        data[32] = 0xff
    tex = asset
    rs = []
    if table:
        # A signed-positive table base, with the indexed word just inside the runner's mapped RAM.
        slot = 0x80000000
        tex = slot - frame_key * 4
        assert 0x10000000 <= tex < 0x80000000
        rs.append(Region(words_be([asset]), addr=slot))
        frame_key = 0
    ctex, cframe = (asset, frame_key) if cache else (0x7ffe, 0x1234)
    def cache_word(hi):
        return words_be([((hi & 0xffff) << 16) | rnd.getrandbits(16)])

    cached_combine = rnd.choice([0, 1, 2, 4, 5, 6, -1])
    render = (1 if flags & 0x20 else 3 if flags & 0x2000 else 2)
    if control:
        cached_combine = 0
    cam = [rnd.choice([-1., -0.5, 0., 0.5, 1., rnd.uniform(-1., 1.)]) for _ in range(2)]
    cam_words = list(map(f2b, cam))
    if trap is not None:
        cam_words[1] = trap
    desc = DESC if static_index is None else 0x8009053c
    descriptor = Region(words_be([tex]), addr=DESC) if static_index is None else Region(words_be([tex]), name="D_8009053C")
    # On the MIPS side the sd addresses are KSEG1. The runner maps that range onto the cached RDRAM.
    rs += [Region(rnd.randbytes(0xc0), addr=(FX - 0x30) | 0x20000000, layout="h", out=True),
           Region(data, addr=FX + 0x90, layout=[("b", 8), ("h", 12), ("b", 8)], out=True),
           Region(rnd.randbytes(128), addr=DL, out=True), descriptor,
           Region(words_be([0] * index + [desc]), name="gEffectAnimTextures"),
           Region(cache_word(ctex), name="gCachedTexture", out=True),
           Region(cache_word(cframe), name="gCachedTextureFrame", out=True),
           Region(half(cached_combine), name="gCachedCombineKey", layout="h", out=True),
           Region(half(0 if mode_miss else render if control else rnd.choice([0, render])),
                  name="gCachedRenderModeKey", layout="h", out=True),
           Region(half(rnd.choice([alpha, -1])), name="gCachedPrimA", layout="h", out=True),
           Region(words_be([rnd.choice([0, 0x8000, 0xc000])]), name="gSpriteTlutMode", out=True),
           Region(bytes([buffer & 255]), name="gDrawBufferIndex", layout="b"),
           Region(words_be(cam_words), name="gMainCameraAngleSinCos")]
    for i, (name, offset, layout) in enumerate(VIEWS):
        low_bit = hidden if i == view else not hidden
        rs.append(Region(bytes(offset) + words_be([0xabcdef00 | low_bit]), name=name, layout=layout))
    # The US producer rounds 0x800de048 up to 0x800de080 for its 64x64 CI8 image.
    # Every other texel in this span has the opposite bit, including raw backing offset 0x27b
    # in the runner, whose backing array is deliberately 64-byte aligned.
    shadow_bit = hidden if view == 3 else not hidden
    shadow = bytearray([0xa6 | (not shadow_bit)]) * 0x280
    shadow[9 * 64 + 3] = 0x58 | shadow_bit
    rs.append(Region(shadow, name="D_800DE080", layout="b"))

    def signed_half(n):
        return ((n + 0x8000) % 0x10000) - 0x8000

    results = []
    if not (flags & 0x8000 and hidden):
        if (signed_half(ctex) & 0xffffffff) != (asset & 0xffffffff) or signed_half(cframe) != frame_key:
            results.extend([DL + 16, rnd.choice([0, 0x8000, 0xc000])])
        for angle in angles:
            if angle >> 8:
                results.extend(f2b(v) for v in [rnd.uniform(-1., 1.), rnd.uniform(-1., 1.)])
    return Case([DL, FX, view], rs + callees.regions(results, 7),
                note="flags=%04x view=%d hidden=%d frame=%d buffer=%d table=%d" %
                     (flags, view, hidden, frame, buffer, table))


def cases(rnd, count):
    for alias in (0, 10, 13):
        yield case(rnd, 0, 0, False, 0x100, (0, 0), 0, 3, False, static_index=alias)
    for y, hidden in [(0, False), (3, False), (3, True)]:
        yield case(rnd, 0x8000, 0, hidden, 0, (0, 0), 0, y, True, control=True)
    for view in range(4):
        for hidden in (False, True):
            yield case(rnd, 0x8000, view, hidden, -1, (0, 0), 1, 3, True)
    for flag in (0, 8, 16, 0x400, 0x1000, 0x2000, 0x820, 0x600, 0x4000, 0x7fff):
        for y in (0, 3, -32768):
            yield case(rnd, flag, 0, False, 0x1234, (0, 0), 0, y, True)
    for frame in (0x100, 0x7fff, -1, -32768):
        yield case(rnd, 0x800, 3, False, frame, (0xff00, 0x8001), 1, -1, False, True)
    for bad in (1, 0x7fbfffff, 0x7fc00000, 0x7f800000, 0x7f7fffff):
        yield case(rnd, 8, 0, False, 0, (0, 0), 0, 0, False, trap=bad)
    for _ in range(100 * count):
        yield case(rnd, rnd.getrandbits(16), rnd.randrange(4), rnd.randrange(2),
                   rnd.randint(-32768, 32767), tuple(rnd.choice([0x7f, rnd.getrandbits(16)]) for _ in range(2)),
                   rnd.choice([-1, 0, 1]), rnd.randint(-32768, 32767), rnd.randrange(2))
    # A texture and combine hit leaves a pending pipe sync for the render-mode change alone.
    yield case(rnd, 0x20, 0, False, 0, (0, 0), 0, 0, True, control=True, mode_miss=True)


SPECS = [Spec("effect_drawQuadFx", ["i"] * 3, "i", cases,
              entry_regs={"s0": sx32(FX)},
              cover=["effect_drawQuadFx", "effect_drawQuadFxVertices", "effect_drawQuadFxRenderMode",
                     "effect_drawQuadFxTriangles"], cover_end={"effect_drawQuadFxTriangles": 0x150a6fa0},
              callees=["sprite_loadDescFrame", "math_sinBinAngle", "math_cosBinAngle"])]
