"""US actorhitmesh.s: actor proximity, heap calls, transformed Vtx and XZ/Y triangle bounds."""
import itertools
import struct

import callees
from fpu import GAME_FCR31, f2b
from gen import words_be
from harness import Case, Region, Spec

ACTORS, ACTOR_SIZE = 0x800cc2d0, 0x32c
RUNS, MATRICES, SOURCE, TRIS = 0x80700000, 0x80701000, 0x80702000, 0x80703000
OUTPUTS = (0x80704000, 0x80705000, 0x80706000)


def halves(values):
    return b"".join(struct.pack(">H", v & 0xffff) for v in values)


def case(rnd, *, gate="near", other=1, slot=0, model=3, present=0, fail=None, fixed=False,
         bad_matrix=None, radius=5.0, rounding=0, positions=None, column=None):
    # Slot 25 is allocated game memory, just past the scan.
    last = max(slot, other, 25 if positions is not None or gate in ("alone", "far") else 1)
    here, there = positions or ((-7, 9), (-4, 13.001 if gate == "far" else 13))
    actors = bytearray((last + 1) * ACTOR_SIZE)

    def actor_words(slot, offset, values):
        pos = slot * ACTOR_SIZE + offset
        actors[pos:pos + len(values) * 4] = words_be(values)

    actor_words(slot, 0, [int(gate != "inactive")])
    actors[slot * ACTOR_SIZE + 4:slot * ACTOR_SIZE + 8] = bytes([model, 0x5a, 0x8b, 0xfe])
    actor_words(slot, 0x14, [f2b(here[0]), f2b(17), f2b(here[1])])
    actor_words(slot, 0xf8, [0x4004 if gate != "flag" else 0x80000004])
    actor_words(slot, 0x1d4, [MATRICES if gate != "bones" else 0])
    actor_words(slot, 0x264, [addr if present & (1 << i) else 0 for i, addr in enumerate(OUTPUTS)])
    actor_words(slot, 0x270, [f2b(radius)])
    if gate != "alone":
        actor_words(other, 0, [0x80000008])
        # The y component is deliberately outside the cull radius.
        actor_words(other, 0x14, [f2b(there[0]), f2b(-9000), f2b(there[1])])
    regions = [Region(actors, name="movement_obj", layout=[("w", slot * ACTOR_SIZE // 4 + 1), ("b", 4), ("w", None)], out=True)]

    if fixed:
        # Every strict min/max branch with b or c as the extreme, plus a repeated vertex.
        verts = [(-32768, 1, 32767), (0, -32768, -1), (32767, 32767, -32768)]
        runs = [(0, 1, 1), (96, 0, 3), (64, 2, 0)]
        tris = list(itertools.permutations(range(3))) + [(2, 2, 2)]
        matrices = [[f2b(float(row == col)) for row in range(4) for col in range(4)] for _ in range(2)]
    else:
        verts, runs = [], []
        for k in range(rnd.randint(1, 4)):
            size = rnd.randint(1, 5)
            runs.append((k * 144, size, rnd.randrange(2)))
            verts.extend(tuple(rnd.randint(-32768, 32767) for _ in range(3)) for _ in range(size))
        tris = [rnd.choices(range(len(verts)), k=3) for _ in range(rnd.randint(1, 8))]
        matrices = [[f2b(rnd.choice([0.5, -1.5, 1.0, rnd.uniform(-2.5, 2.5)]))
                     for _ in range(16)] for _ in range(2)]
    if column is not None:
        # With all three coordinates 1, the first vertex measures (a + b) + (c + translation).
        verts[0] = (1, 1, 1)
        axis, entries = column
        for matrix in matrices:
            matrix[axis::4] = list(map(f2b, entries))
    if bad_matrix is not None:
        for matrix in matrices:
            matrix[12] = bad_matrix
    # Input Vtx runs can have gaps. Output Vtx have the full 16-byte stride and retain unused attributes.
    pos = 0
    for offset, size, _ in runs:
        if size:
            data = b"".join(halves(v) + rnd.randbytes(10) for v in verts[pos:pos + size])
            regions.append(Region(data, addr=SOURCE + offset, layout="h"))
            pos += size
    regions += [Region(words_be([x for off, n, bone in runs for x in (SOURCE + off, n, bone)]), addr=RUNS),
                Region(words_be([x for m in matrices for x in m]), addr=MATRICES),
                Region(words_be([16 * i for tri in tris for i in tri]), addr=TRIS)]
    for name, value in [("gModelVtxRuns", 0 if gate == "runs" else RUNS), ("gModelTris", TRIS)]:
        regions.append(Region(words_be([0] * model + [value]), name=name))
    for name, value in [("gModelVtxRunCounts", len(runs)), ("gModelVertexCounts", len(verts)),
                        ("gModelTriCounts", len(tris))]:
        regions.append(Region(halves([0] * model + [value]), name=name, layout="h"))
    for addr, size in zip(OUTPUTS, (len(verts) * 16, len(tris) * 8, len(tris) * 4)):
        regions.append(Region(rnd.randbytes(size + 16), addr=addr - 8, layout="h", out=True))
    allocations = [0 if fail == i else ptr for i, ptr in enumerate(OUTPUTS) if not present & (1 << i)]
    regions += callees.regions(allocations, 6)
    note = f"{gate}, slot {slot}, other {other}, model {model}, present {present}, fail {fail}, rounding {rounding}"
    if positions is not None:
        note += f", positions {positions}, radius {radius}"
    if column is not None:
        note += f", bone column {column}"
    return Case([ACTORS + slot * ACTOR_SIZE], regions, fcr31=(GAME_FCR31 & ~3) | rounding, note=note)


def cases(rnd, count):
    for gate in ("inactive", "bones", "flag", "runs", "alone", "far"):
        yield case(rnd, gate=gate, present=7, fixed=True)
    yield case(rnd, gate="alone", radius=5.001, fixed=True)
    yield case(rnd, other=25, present=7, fixed=True)
    yield case(rnd, other=24, model=186, radius=-5, fixed=True)
    yield case(rnd, other=0, slot=18, model=48, fixed=True)
    for present in range(8):
        yield case(rnd, present=present, fixed=True)
        for i in range(3):
            if not present & (1 << i):
                yield case(rnd, present=present, fail=i, fixed=True)
    for bad in (1, 0x7fbfffff, 0x7fc00000, 0x7f800000, f2b(2.0 ** 32)):
        yield case(rnd, fixed=True, bad_matrix=bad)
    smallest = 2.0 ** -126
    adjacent = smallest + 2.0 ** -149
    for mode in range(4):
        for radius, a, b in [
            (0, (0, 0), (2.0 ** -64, 0)),                 # tiny distance squared
            (2.0 ** -64, (0, 0), (0, 2.0 ** -63)),       # tiny radius squared
            (2.0 ** -63 - 2.0 ** -87, (0, 0), (0, 2.0 ** -63)),  # square just below the normal range
            (0, (0, smallest), (0, adjacent)),           # tiny coordinate subtraction
            (0, (adjacent, 0), (smallest, 0)),           # same subtraction, negative
            (0, (smallest, 0), (smallest, 0)),           # exact cancellation
        ]:
            yield case(rnd, present=7, fixed=True, radius=radius, positions=(a, b), rounding=mode)
        for sign in (-1, 1):
            for axis, terms in enumerate(((adjacent, -smallest, 0, 0),
                                          (0, 0, adjacent, -smallest),
                                          (adjacent, 0, 0, -smallest))):
                yield case(rnd, present=7, fixed=True, rounding=mode,
                           column=(axis, [sign * v for v in terms]))
        yield case(rnd, present=7, fixed=True, rounding=mode, column=(0, [smallest, -smallest, 0, 0]))
    # Denormal inputs trap in mul.s (radius) and sub.s (coordinate) before a mesh can be written.
    yield case(rnd, present=7, fixed=True, radius=2.0 ** -149, positions=((0, 0), (0, 0)))
    yield case(rnd, present=7, fixed=True, positions=((0, 0), (0, 2.0 ** -149)))
    for _ in range(120 * count):
        yield case(rnd, model=rnd.randrange(187), present=rnd.randrange(8), rounding=rnd.randrange(4))


SPECS = [Spec("collision_updateActorHitMesh", ["i"], "v", cases,
              cover=["collision_updateActorHitMesh", "func_150A4EF4", "func_150A4F5C"],
              cover_end={"func_150A4F5C": 0x150a4fa0}, callees=["allocate_memory", "heap_free"])]
