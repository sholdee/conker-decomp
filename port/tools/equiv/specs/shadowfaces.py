"""shadow_projectLevelFaces, shadow_projectPropFaces and their helper shadow_clipCodeVertex (conker/src/game/Shadow/ShadowFaces/shadowfaces.s)
against port/src/asm/shadowfaces.c.

Each case has a bitmap of faces, one word past its end (the original loads it before its end test), the bounds and
the three vertex pointers of each marked face, a pool of vertices, a matrix, the two scales and the two planes. The
matrices are often small integers, so that the products are exact and the edge cases happen: a depth on a plane, an
|x| or |y| equal to -z, -0.0 before the scale (the sign test reads the bits, and some cases make every x -0.0), and a face whose two cross products
are equal. Bounds that touch the shadow's area on each side. out at or past end at the entry, end in the middle of a
face, and end 0 (the compare is signed, so no out in the RAM window reaches it). The trap inputs: NaN, denormal and
infinite elements of the matrix, the scales and the planes."""

from fpu import f2b
from gen import FLOAT_EDGES, QNAN, words_be
from harness import Case, Region, Spec

SPECS = []

# Leave room for 187 * 32 triangles of three native pointers each on the 64-bit host.
BITS, BOUNDS, TRIS, VERTS, MTX, OUT = 0x80500000, 0x80510000, 0x80520000, 0x80548000, 0x80550000, 0x80560000
FACE = 0x3C  # three ShadowVtx
SENTINEL = 0xA5

def halves_be(hs):
    return b"".join((h & 0xFFFF).to_bytes(2, "big") for h in hs)

def bitmap(rnd):
    """The bitmap's words: few faces in most cases, sometimes the full 187 words of shadow_gatherLevelFaces with
    words at each end, and words with bit 31 or every bit set."""
    n = rnd.choice([0, 1, 1, 2, 3, 4, 6, 187] + [1, 2, 3, 4, 5] * 2)
    words = []
    for i in range(n):
        k = rnd.random()
        if n == 187 and 2 < i < 184 and k < 0.97:
            words.append(0)
        elif k < 0.2:
            words.append(0)
        elif k < 0.3:
            words.append(rnd.choice([1, 0x80000000, 0xFFFFFFFF, 0x80000001, 0x55555555]))
        else:
            words.append(rnd.getrandbits(32) & rnd.getrandbits(32))
    return words

def matrix(rnd):
    """Twelve elements as float bits: small integers (with -0.0), a light view (rotation and translation), or
    random; sometimes an edge value."""
    k = rnd.random()
    if k < 0.45:
        m = [float(rnd.choice([0, 0, 1, -1, 2, -2, 3])) for _ in range(16)]
        m = [f2b(v) if v != 0 or rnd.random() < 0.6 else 0x80000000 for v in m]
    elif k < 0.8:
        m = [f2b(rnd.uniform(-1.0, 1.0)) for _ in range(16)]
        for i in (12, 13, 14):
            m[i] = f2b(rnd.uniform(-3000.0, 3000.0))
    else:
        m = [f2b(rnd.uniform(-1e4, 1e4)) for _ in range(16)]
    if rnd.random() < 0.06:
        m[rnd.randrange(16)] = rnd.choice(FLOAT_EDGES)
    return m


def negative_zero_x(rnd, m, verts):
    """x before the scale is -0.0 for each vertex: -0.0 in the x column and in its translation, and coordinates of 0
    or more, so that each product is -0.0. The depth is positive, so that |x| > -z and the sign test runs."""
    for i in (0, 4, 8, 12):
        m[i] = 0x80000000
    m[14] = f2b(float(rnd.randint(1, 50)))
    for v in verts:
        v[:] = [abs(c) % 30000 for c in v]

def scalars(rnd):
    """gShadowProjScaleX and Y, D_800D3688 (near) and D_800D368C (far)."""
    k = rnd.random()
    if k < 0.4:
        sx, sy = rnd.choice([1.0, 1.0, 2.0, -1.0, 0.5]), rnd.choice([1.0, 1.0, 2.0, -1.0, 0.5])
    else:
        sx, sy = rnd.uniform(-4.0, 4.0), rnd.uniform(-4.0, 4.0)
    k = rnd.random()
    if k < 0.15:
        near = far = 0.0  # the game's value when no light is set
    elif k < 0.6:
        near, far = float(rnd.randint(-40, 0)), float(rnd.randint(-40, 40))
    else:
        near, far = rnd.uniform(-5000.0, 0.0), rnd.uniform(-5000.0, 100.0)
    vals = [f2b(sx), f2b(sy), f2b(near), f2b(far)]
    if rnd.random() < 0.05:
        vals[rnd.randrange(4)] = rnd.choice(FLOAT_EDGES)
    return vals


def level_case(words, tail, bounds, tris, verts, area, mtx, params, end, note):
    minx, maxx, minz, maxz = area
    sx, sy, near, far = params
    out_bytes = FACE * (sum(w.bit_count() for w in words) + 1)
    regions = []
    if bounds:
        regions += [Region(halves_be(bounds), addr=BOUNDS, layout="h"), Region(words_be(tris), addr=TRIS)]
    regions += [Region(words_be(words + [tail]), addr=BITS),
                Region(words_be([BITS + 4 * len(words)]), name="gShadowFaceBitsEnd"),
                Region(words_be([BOUNDS]), name="gCurMapTriXZBounds"),
                Region(words_be([TRIS]), name="gShadowFaceTris"),
                Region(halves_be([c for v in verts for c in v]), addr=VERTS, layout="h"),
                Region(words_be(mtx), addr=MTX),
                Region(words_be([sx]), name="gShadowProjScaleX"), Region(words_be([sy]), name="gShadowProjScaleY"),
                Region(words_be([near]), name="D_800D3688"), Region(words_be([far]), name="D_800D368C"),
                Region(words_be([minx & 0xFFFFFFFF]), name="gShadowAreaMinX"),
                Region(words_be([maxx & 0xFFFFFFFF]), name="gShadowAreaMaxX"),
                Region(words_be([minz & 0xFFFFFFFF]), name="gShadowAreaMinZ"),
                Region(words_be([maxz & 0xFFFFFFFF]), name="gShadowAreaMaxZ"),
                Region(bytes([SENTINEL]) * out_bytes, addr=OUT, out=True)]
    return Case([BITS, OUT, MTX, end], regions, note=note)


def cases(rnd, count):
    # A MIPS quiet NaN leaves the face visible. The write reaches end exactly, so dropping the face
    # changes the output bytes but leaves the return pointer at OUT.
    identity = [f2b(1.) if i % 5 == 0 else 0 for i in range(16)]
    for plane, near, far in (("near", QNAN, 0), ("far", f2b(-13.), QNAN)):
        yield level_case([1], 0, [-2, -8, 4, -8], [VERTS, VERTS + 6, VERTS + 12],
                         [(-2, -2, -8), (4, -2, -8), (0, 4, -8)], [-16, 16, -16, 16], identity,
                         [f2b(1.), f2b(1.), near, far], OUT + FACE, "quiet NaN on the %s plane" % plane)

    for _ in range(1500 * count):
        words = bitmap(rnd)
        faces = [32 * i + b for i, w in enumerate(words) for b in range(32) if w >> b & 1]
        span = rnd.choice([3, 20, 300, 32767])
        nverts = rnd.choice([3, 4, 8, 40])
        verts = [[rnd.randint(-span, span) for _ in range(3)] for _ in range(nverts)]
        for v in verts:
            if rnd.random() < 0.1:
                v[rnd.randrange(3)] = rnd.choice([0, -32768, 32767, 1, -1])
        area = [rnd.randint(-span, 0), rnd.randint(0, span), rnd.randint(-span, 0), rnd.randint(0, span)]
        minx, maxx, minz, maxz = area
        top = max(faces) + 1 if faces else 0
        bounds, tris = [0] * (4 * top), [VERTS] * (3 * top)  # the faces that are not marked: never read
        for f in faces:
            if rnd.random() < 0.3:  # bounds on the area's edges, inside or one past
                b = [rnd.choice([maxx, maxx + 1, minx]), rnd.choice([maxz, maxz + 1, minz]),
                     rnd.choice([minx, minx - 1, maxx]), rnd.choice([minz, minz - 1, maxz])]
            else:
                lo = [rnd.randint(-span - 5, span) for _ in range(2)]
                b = [lo[0], lo[1], lo[0] + rnd.randint(0, span), lo[1] + rnd.randint(0, span)]
            bounds[4 * f:4 * f + 4] = [max(-32768, min(32767, c)) for c in b]
            tris[3 * f:3 * f + 3] = [VERTS + 6 * rnd.randrange(nverts) for _ in range(3)]
        out_bytes = FACE * (len(faces) + 1)
        k = rnd.random()
        if k < 0.1:
            end = 0  # signed: never reached
        elif k < 0.2:
            end = OUT - rnd.choice([0, 4, 0x14])  # at or before out at the entry: the first face is written
        elif k < 0.5 and faces:
            end = OUT + FACE * rnd.randint(0, len(faces)) + rnd.choice([0, 4, 0x14, 0x28, 0x38])
        else:
            end = OUT + out_bytes + rnd.choice([0, 0x100])
        mtx = matrix(rnd)
        if rnd.random() < 0.08:
            negative_zero_x(rnd, mtx, verts)
        params = scalars(rnd)
        yield level_case(words, rnd.getrandbits(32), bounds, tris, verts, area, mtx, params, end,
                         "%d words, %d faces" % (len(words), len(faces)))

SPECS.append(Spec("shadow_projectLevelFaces", ["i", "i", "i", "i"], "i", cases,
                  cover=["shadow_projectLevelFaces", "func_150A5C88", "shadow_clipCodeVertex"]))


def prop_cases(rnd, count):
    """The two selected props have different vertex blocks and non-consecutive face ranges."""
    objects, blocks = 0x80570000, 0x80571000
    for case in range(24 + 160 * count):
        # Include each bounds rejection, both windings, shared clip planes, and partially clipped faces.
        extent = 16
        vertices = [[-2, -2, -8], [0, 4, -8], [4, -2, -8]]
        if case >= 24:
            vertices = [[rnd.randint(-18, 18), rnd.randint(-18, 18), rnd.randint(-12, 1)] for _ in vertices]
        mtx = [0] * 16
        for i in (0, 5, 10, 15):
            mtx[i] = f2b(1.)
        near = f2b(-13.)
        if case >= 24 and case % 32 == 1:
            mtx[4] = rnd.choice(FLOAT_EDGES)
        if case in (9, 10):
            near = (0x7fbfffff, 0x7fc00000)[case - 9]
        regions = [Region(halves_be([2, 0]), addr=BITS, layout="h"),
                   Region(words_be([2]), name="D_800DF0E4"),
                   Region(words_be([objects]), name="db_Object_array"),
                   Region(words_be([blocks]), name="gObjectBlocks"),
                   Region(words_be([VERTS, 0, VERTS + 0x100]), addr=blocks),
                   Region(words_be([TRIS]), name="gShadowFaceTris"),
                   Region(words_be([BOUNDS]), name="gCurMapTriXZBounds"),
                   Region(words_be(mtx), addr=MTX)]
        bounds = []
        offsets = []
        for face in range(5):
            b = [-extent, -extent, extent, extent]
            reject = (face + case) % 9
            if reject < 4:
                b[reject] = extent + 1 if reject < 2 else -extent - 1
            bounds.extend(b)
            offsets.extend([4, 10, 16] if (face + case) % 2 else [4, 16, 10])
        for index, first, vbase in ((0, 0, VERTS), (2, 3, VERTS + 0x100)):
            coords = [n + index for v in vertices for n in v]
            regions.append(Region(halves_be(coords), addr=vbase + 4, layout="h"))
            regions.append(Region(halves_be([2, first]), addr=objects + 0xA0 * index + 0x56, layout="h"))
        for name, value in (("gShadowAreaMinX", -extent), ("gShadowAreaMaxX", extent),
                            ("gShadowAreaMinZ", -extent), ("gShadowAreaMaxZ", extent),
                            ("gShadowProjScaleX", f2b(-1. if case % 8 == 3 else 1.)),
                            ("gShadowProjScaleY", f2b(1.)), ("D_800D3688", near),
                            ("D_800D368C", f2b(0.))):
            regions.append(Region(words_be([value & 0xffffffff]), name=name))
        regions.extend([Region(halves_be(bounds), addr=BOUNDS, layout="h"),
                        Region(words_be(offsets), addr=TRIS),
                        Region(bytes([SENTINEL]) * (4 * FACE), addr=OUT, out=True)])
        end = [OUT + 4 * FACE + 4, OUT, OUT + FACE, OUT + FACE + 4, 0][case % 5]
        yield Case([BITS, OUT, MTX, end], regions, note=f"prop shadow {case}")


SPECS.append(Spec("shadow_projectPropFaces", ["i"] * 4, "i", prop_cases,
                  cover=["shadow_projectPropFaces", "func_150A5F88", "func_150A5FA4", "func_150A60C4"]))
