"""Compare the vertex and parameter writes of the five wave routines of wavevertices.s: modes 0 and 1, each with and
without a weight for each vertex, and the weighted mode 2."""
import re
import struct

from harness import Case, Region, Spec
from image import REPO

DST, SRC, PARAMS, PHASES, COLORS = (0x80710000, 0x80730000, 0x80750000, 0x80760000, 0x80770000)
WEIGHTS, ANGLES = 0x80780000, 0x80790000
BARN_COLOR = bytes([127] * 6)
BOUNDARY_PHASES = bytes([0, 1, 63, 64, 65, 127, 128, 129, 191, 192, 193, 255])


def cosine_data():
    # This matching C table supplies the original data when no ROM or ELF is present.
    source = (REPO / "conker/src/game_22B560.c").read_text()
    values = re.search(r"const f32 gCosTable\[65\] = \{([^}]+)\};", source).group(1)
    return struct.pack(">65f", *(float(value) for value in re.findall(r"([\d.]+)f", values)))


def case(rnd, table, amplitude, phase, speed, phases, colors, in_place=False, separate_colors=False):
    count = len(phases)
    vertex_layout = [("h", 6), ("b", 4)] * (count + 2)
    src = DST if in_place else SRC
    source_vertices = bytearray(rnd.randbytes((count + 2) * 16))
    for i in range(count):
        y = rnd.choice([-32768, -1, 0, 1, 32767, rnd.randint(-32768, 32767)])
        struct.pack_into(">h", source_vertices, (i + 1) * 16 + 2, y)
    params = bytearray(rnd.randbytes(28))
    struct.pack_into(">f", params, 4, amplitude)
    struct.pack_into(">Hb", params, 16, phase, speed)
    color_ptr = COLORS if separate_colors else PARAMS + 20
    if not separate_colors:
        params[20:26] = colors

    # Each vertex buffer has one guard vertex at each end. Compare untouched fields too.
    regions = [
        Region(table, addr=0x8009A220, out=True),
        Region(params, addr=PARAMS, layout="w2,h5,b10", out=True),
        Region(phases, addr=PHASES, layout="b", out=True),
        Region(source_vertices, addr=src, layout=vertex_layout, out=True),
    ]
    if not in_place:
        regions.append(Region(rnd.randbytes(len(source_vertices)), addr=DST, layout=vertex_layout, out=True))
    if separate_colors:
        regions.append(Region(colors, addr=COLORS, layout="b", out=True))
    return Case([DST + 16, count, PARAMS, color_ptr, PHASES, src + 16], regions,
                note=f"amplitude={amplitude} phase={phase:#x} speed={speed} in_place={in_place}")


def cases(rnd, count):
    table = cosine_data()
    # The Barn chapter enters with 155 vertices and separate source and destination buffers.
    yield case(rnd, table, 30.0, 0, 77, bytes((i * 15) & 255 for i in range(155)), BARN_COLOR)
    for phase in (0, 77, 0xFFF):
        for start in range(0, 256, 64):
            yield case(rnd, table, 30.0, phase, 77, bytes(range(start, start + 64)), BARN_COLOR)
    yield case(rnd, table, 0.0, 0, -1, bytes([0]), BARN_COLOR, in_place=True)
    yield case(rnd, table, -0.0, 0xFFFF, 127, BOUNDARY_PHASES, BARN_COLOR)
    for amplitude in (0.5, 1.5, 2.5, -0.5, -1.5, -2.5, 65536.0):
        yield case(rnd, table, amplitude, 0, -128, BOUNDARY_PHASES,
                   bytes([0, 255, 255, 255, 0, 1]), separate_colors=True)
    for _ in range(100 * count):
        yield case(rnd, table, rnd.uniform(-1024, 1024), rnd.randrange(0x1000),
                   rnd.randint(-128, 127), rnd.randbytes(rnd.randint(1, 24)), rnd.randbytes(6),
                   in_place=rnd.choice((False, True)), separate_colors=rnd.choice((False, True)))


# The weighted routines -------------------------------------------------------------------------------------------
# A weight list for n vertices. Most weights are above 0, so that the vertices after a weight of 0 or less (whose
# phase and weight the mode 1 and mode 2 routines read again) differ from their own.
def weight_list(rnd, n):
    out = []
    for _ in range(n):
        r = rnd.random()
        if r < 0.7:
            out.append(rnd.uniform(0.0, 1024.0))
        elif r < 0.8:
            out.append(rnd.choice((0.0, -0.0)))
        elif r < 0.9:
            out.append(-rnd.uniform(0.0, 1024.0))
        else:
            out.append(rnd.randint(1, 200) + 0.5)  # a product of x.5 where the cosine is 1 or -1
    return out


def weighted_case(rnd, table, routine, phase, speed, phases, weights, colors=None, angles=None, amplitude=None,
                  in_place=False):
    """A case of prop_waveVertices (no weights), prop_waveVerticesWeighted, prop_waveVerticesMode1Weighted or
    prop_waveVerticesMode2Weighted."""
    count = len(phases)
    vertex_layout = [("h", 6), ("b", 4)] * (count + 2)
    src = DST if in_place else SRC
    source_vertices = bytearray(rnd.randbytes((count + 2) * 16))
    for i in range(count):
        y = rnd.choice([-32768, -1, 0, 1, 32767, rnd.randint(-32768, 32767)])
        struct.pack_into(">h", source_vertices, (i + 1) * 16 + 2, y)
    params = bytearray(rnd.randbytes(28))
    struct.pack_into(">f", params, 4, rnd.uniform(-1024, 1024) if amplitude is None else amplitude)
    struct.pack_into(">Hb", params, 16, phase, speed)
    regions = [
        Region(table, addr=0x8009A220, out=True),
        Region(params, addr=PARAMS, layout="w2,h5,b10", out=True),
        Region(phases, addr=PHASES, layout="b", out=True),
        Region(source_vertices, addr=src, layout=vertex_layout, out=True),
    ]
    if not in_place:
        regions.append(Region(rnd.randbytes(len(source_vertices)), addr=DST, layout=vertex_layout, out=True))
    args = [DST + 16, count, PARAMS]
    if routine == "prop_waveVerticesMode1Weighted":
        regions.append(Region(colors, addr=COLORS, layout="b", out=True))
        args.append(COLORS)
    elif routine == "prop_waveVerticesMode2Weighted":
        regions.append(Region(angles, addr=ANGLES, layout="b", out=True))
        args.append(ANGLES)
    args.append(PHASES)
    if weights is not None:
        data = b"".join(struct.pack(">I", w) if isinstance(w, int) else struct.pack(">f", w) for w in weights)
        regions.append(Region(data, addr=WEIGHTS, layout="w", out=True))
        args.append(WEIGHTS)
    args.append(src + 16)
    return Case(args, regions, note=f"{routine} phase={phase:#x} speed={speed} in_place={in_place}")


def weighted_cases(routine):
    weighted = routine != "prop_waveVertices"

    def gen(rnd, count):
        table = cosine_data()

        def make(phase, speed, phases, weights, angles=None, colors=None, in_place=False, amplitude=None):
            if routine == "prop_waveVerticesMode1Weighted" and colors is None:
                colors = rnd.randbytes(6)
            if routine == "prop_waveVerticesMode2Weighted" and angles is None:
                angles = rnd.randbytes(len(phases))
            return weighted_case(rnd, table, routine, phase, speed, phases, weights if weighted else None,
                                 colors, angles, amplitude, in_place)

        # Every angle once, with each phase step, in four runs of 64 vertices.
        for phase in (0, 77, 0xFFF):
            for start in range(0, 256, 64):
                n = 64
                yield make(phase, 77, bytes(range(start, start + n)), [30.0] * n,
                           angles=bytes(range(start, start + n)), amplitude=30.0)
        # The boundary angles, with products of x.5 (round to nearest even) where the cosine is 1 or -1.
        for w in (0.5, 1.5, 2.5, 127.5, -0.5, 65536.0):
            yield make(0, -128, BOUNDARY_PHASES, [w] * len(BOUNDARY_PHASES), angles=BOUNDARY_PHASES, amplitude=w)
        # A weight of 0, -0, or below 0, first, in the middle and last, before vertices of other phases.
        for bad in (0.0, -0.0, -3.0):
            for at in (0, 5, 11):
                weights = [rnd.uniform(1.0, 512.0) for _ in range(12)]
                weights[at] = bad
                yield make(rnd.randrange(0x1000), rnd.randint(-128, 127), rnd.randbytes(12), weights)
        yield make(0, -1, bytes([0]), [1.0], in_place=True)
        yield make(0xFFFF, 127, BOUNDARY_PHASES, weight_list(rnd, len(BOUNDARY_PHASES)))
        # Weights that trap on the N64 or not on the host (raw bits): quiet and signaling NaNs (c.lt.s raises V), a
        # denormal of each sign (c.lt.s takes it, then mul.s traps on it: E), infinity and 1e10 (cvt.w.s out of range).
        if weighted:
            for bits in (0x7FC00000, 0x7FBFFFFF, 0x00000001, 0x80000001, 0x7F800000, 0x501502F9):
                yield make(0, 3, bytes([0, 64, 128, 192]), [bits, 1.0, 2.0, 3.0])
        for _ in range(100 * count):
            n = rnd.randint(1, 24)
            yield make(rnd.randrange(0x1000), rnd.randint(-128, 127), rnd.randbytes(n), weight_list(rnd, n),
                       in_place=rnd.choice((False, True)))

    return gen


# t2: the plain routine increments it and never reads it. t6: the weighted routines clear it with `and $t6, $t6,
# $zero` when the first vertex has a weight of 0 or less. Neither value reaches a result.
JUNK = 0x13572468
SPECS = [
    Spec("prop_waveVerticesMode1", ["i"] * 6, "v", cases,
         entry_regs={"t2": 0},  # The assembly increments this unused register.
         cover_end={"prop_waveVerticesMode1": ("prop_waveVerticesMode1Weighted", 0)}),
    Spec("prop_waveVertices", ["i"] * 5, "v", weighted_cases("prop_waveVertices"), entry_regs={"t2": JUNK},
         cover_end={"prop_waveVertices": ("prop_waveVerticesMode1", 0)}),
    Spec("prop_waveVerticesWeighted", ["i"] * 6, "v", weighted_cases("prop_waveVerticesWeighted"),
         entry_regs={"t6": JUNK}, cover_end={"prop_waveVerticesWeighted": ("prop_waveVertices", 0)}),
    Spec("prop_waveVerticesMode1Weighted", ["i"] * 7, "v", weighted_cases("prop_waveVerticesMode1Weighted"),
         entry_regs={"t6": JUNK},
         cover_end={"prop_waveVerticesMode1Weighted": ("prop_waveVerticesMode2Weighted", 0)}),
    Spec("prop_waveVerticesMode2Weighted", ["i"] * 7, "v", weighted_cases("prop_waveVerticesMode2Weighted"),
         entry_regs={"t6": JUNK}, cover=["prop_waveVerticesMode2Weighted", "func_150A76F0"],
         cover_end={"prop_waveVerticesMode2Weighted": ("func_150A76F0", 0)}),
]
