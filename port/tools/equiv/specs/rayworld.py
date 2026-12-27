"""collision_castRayWorld and collision_testRayMapTri (conker/src/game/Collision/RayWorld/rayworld.s) against
port/src/asm/rayworld.c (port/docs/research/hasm-equiv.md, "collision_castRayWorld").

collision_testRayMapTri takes its inputs in registers from collision_castRayWorld, so it runs only through it, and
the spec covers both. A case builds the world mesh (map 0: vertices, triangles, bounds, materials and a quad tree
with its leaf lists) and the objects' triangles (map 2), with triangles placed across the ray so that hits, misses
and each test of collision_testRayMapTri occur. The routine calls collision_selectMap (its model keeps $a3, as the
compiled code does), collision_transformPropTris (the original's words) and, through it, allocate_memory.

One path is not given: an object hit with outTri NULL and outSurface not NULL. There the original reads the material
through $gp, the entry of the last triangle tested, and the C stops (port_fatal), because a little-endian host reads
another half of that entry. No game call passes outSurface without outTri. Its instructions run in
the cases with outTri set.
"""
import random

import callees
from fpu import b2f, f2b
from gen import words_be
from harness import Case, Region, Spec

RW = 0x80500000
VERTS, TRIS, XZ, YB, MATS = RW, RW + 0x4000, RW + 0x8000, RW + 0xC000, RW + 0xE000
NODES, LEAVES = RW + 0x10000, RW + 0x12000
VERTS2, TRIS2, XZ2, YB2, MATS2 = RW + 0x30000, RW + 0x34000, RW + 0x36000, RW + 0x38000, RW + 0x3A000
OBJECTS, BLOCKS, DELAYS = RW + 0x40000, RW + 0x42000, RW + 0x42200
SRC, OWN, ALLOC = RW + 0x50000, RW + 0x60000, RW + 0x70000
OUTS = RW + 0x7F000
TABLES = ["gMapTriTables", "gMapTriXZBounds", "gMapTriYBounds", "gMapQuadTrees", "gMapTriCounts"]
CURRENT = ["gCurMapTris", "gCurMapTriXZBounds", "gCurMapTriYBounds", "gCurMapQuadTree", "gCurMapTriCount",
           "gCurMap"]
OBJECT_LAYOUT = "w4,h4,w8,b8,w2,b8,h2,b2,h2,b70"  # WorldObject, with 0x40, 0x44 and 0x50 to 0x5A in host order
OUT_LAYOUT = "w1,h9,b2,w6"  # outTriVerts, outTri (CollisionTri), 2 bytes, hitX hitY hitZ outDist outObject outSurface
OUT_OFFSETS = [0x0, 0x4, 0x18, 0x1C, 0x20, 0x24, 0x28, 0x2C]
LEAF_SPACE = 0x200  # every offset between two nodes fits an s16
# Floats that trap on the N64 as operands: a MIPS quiet NaN, denormals, infinities. Not the MIPS signaling NaN
# 0x7FC00000: the routine compares dy and dz before any arithmetic, and only a signaling NaN raises V there.
TRAP_FLOATS = [0x7FBFFFFF, 0x00000001, 0x807FFFFF, 0x7F800000, 0xFF800000]


def halves_be(hs):
    return b"".join((int(h) & 0xFFFF).to_bytes(2, "big") for h in hs)


def clamp16(v):
    return max(-32768, min(32767, int(round(v))))


def direction(rnd):
    k = rnd.random()
    if k < 0.08:
        return [0.0, 0.0, rnd.choice([1.0, -1.0]) * rnd.uniform(0.1, 50)]  # along z: dx == 0
    if k < 0.16:
        return [rnd.choice([1.0, -1.0]) * rnd.uniform(0.1, 50), rnd.uniform(-5, 5), 0.0]  # along x: dz == 0
    if k < 0.22:
        return [0.0, rnd.choice([1.0, -1.0]) * rnd.uniform(0.1, 50), 0.0]  # vertical
    if k < 0.26:
        return [rnd.choice([0.25, -1.0, 3.0]), 0.0, rnd.choice([0.25, -1.0, 3.0])]  # |dx| == |dz| sometimes
    return [rnd.uniform(-1, 1), rnd.uniform(-0.6, 0.6), rnd.uniform(-1, 1)]


def tri_across(rnd, p, size, span):
    """Three integer vertices of a triangle around point p (which it contains, or nearly)."""
    out = []
    for _ in range(3):
        out.append([clamp16(max(-span, min(span, p[k] + rnd.uniform(-size, size)))) for k in range(3)])
    if rnd.random() < 0.15:  # flat in y, or vertical: planes parallel to some rays
        if rnd.random() < 0.5:
            for v in out:
                v[1] = clamp16(p[1])
        else:
            for v in out:
                v[0] = clamp16(p[0])
    return out


def make_tris(rnd, start, d, n, span):
    """n triangles: some across the ray ahead of the start, some behind it, the rest anywhere."""
    length = sum(c * c for c in d) ** 0.5 or 1.0
    u = [c / length for c in d]
    tris = []
    for _ in range(n):
        k = rnd.random()
        if k < 0.55:
            t = rnd.uniform(0, span * 1.5) if rnd.random() < 0.8 else rnd.uniform(-span * 0.3, 0)
            p = [start[i] + u[i] * t for i in range(3)]
            tris.append(tri_across(rnd, p, rnd.choice([3, 20, 60, 200, 600]), span))
        else:
            p = [rnd.uniform(-span, span) for _ in range(3)]
            tris.append(tri_across(rnd, p, rnd.choice([20, 200, 1500]), span))
    return tris


def bounds_of(rnd, tri):
    xs, ys, zs = [v[0] for v in tri], [v[1] for v in tri], [v[2] for v in tri]
    xz, y = [min(xs), min(zs), max(xs), max(zs)], [min(ys), max(ys)]
    if rnd.random() < 0.06:  # bounds that do not fit: each test of the hit point against them fails sometimes
        i = rnd.randrange(4)
        xz[i] += rnd.choice([-40, 40])
    if rnd.random() < 0.04:
        y[rnd.randrange(2)] += rnd.choice([-40, 40])
    return [clamp16(c) for c in xz], [clamp16(c) for c in y]


def leaf_list(indices):
    out = bytearray()
    prev = None
    for i in indices:
        if prev is None or i - prev >= 0x80:
            out += bytes([0x80 | (i >> 8), i & 0xFF])
        else:
            out.append(i - prev)
        prev = i
    out.append(0)
    if len(out) & 1:
        out.append(0)
    return bytes(out)


def make_tree(rnd, xzb, span):
    """A quad tree over the square of half size `span`: the inner nodes at NODES (16 bytes each), each leaf with
    its list at LEAVES + LEAF_SPACE * i. Returns (regions, the root's address, the root)."""
    inner, leaves = [], []  # inner: [x, z, half, address, children]; leaves: [x, z, half, address, list]

    def build(x, z, half, depth):
        split = depth < 3 and half > 64 and (depth == 0 or rnd.random() < 0.45) and len(leaves) < 30
        if split:
            node = [x, z, half, NODES + 16 * len(inner), []]
            inner.append(node)
            q = half // 2
            for cx, cz in ((x - q, z - q), (x + q, z - q), (x - q, z + q), (x + q, z + q)):
                node[4].append(build(cx, cz, q, depth + 1))
            return node
        idx = [i for i, b in enumerate(xzb) if b[0] <= x + half and x - half <= b[2] and b[1] <= z + half
               and z - half <= b[3]]
        lst = leaf_list(idx)[:LEAF_SPACE - 16]
        node = [x, z, half, LEAVES + LEAF_SPACE * len(leaves), lst]
        leaves.append(node)
        return node

    root = build(0, 0, span, 0)

    def fields(node, nxt):
        child = node[4][0][3] - node[3] if isinstance(node[4], list) else 0
        return [0, 0, nxt, node[2], node[0], node[1], child]

    nexts = {root[3]: 0}
    for node in inner:
        kids = node[4]
        for a, b in zip(kids, kids[1:]):
            nexts[a[3]] = b[3] - a[3]
        nexts[kids[-1][3]] = 0
    regions = []
    if inner:
        words = []
        for node in inner:
            words += fields(node, nexts[node[3]]) + [0]
        regions.append(Region(halves_be(words), addr=NODES, layout="h"))
    for node in leaves:
        regions.append(Region(halves_be(fields(node, nexts[node[3]])) + node[4], addr=node[3], layout="h7,b*"))
    return regions, root[3], root


def first_leaf(node, x, z):
    """The leaf that the routine's first walk finds for (x, z), or None."""
    while True:
        cx, cz, h = node[0], node[1], node[2]
        if not (cx - h <= x <= cx + h and cz - h <= z <= cz + h):
            return None
        if not isinstance(node[4], list):
            return node
        node = next((k for k in node[4] if k[0] - k[2] <= x <= k[0] + k[2] and k[1] - k[2] <= z <= k[1] + k[2]),
                    None)
        if node is None:
            return None


def exit_distance(leaf, z, dz):
    """For a ray along z (dx 0): the routine's x/z distance from the start to its first exit point, (cz + h) + 10
    or (cz - h) - 10, in single precision. A maxDist of exactly this value stops the walk there."""
    ez = (leaf[1] - leaf[2] - 10) if dz < 0 else (leaf[1] + leaf[2] + 10)
    return f2b(abs(b2f(f2b(b2f(z) - ez))))


def make_objects(rnd, start, d, span, far=False):
    """The world objects and their triangles in map 2. Returns (regions, the allocate_memory script, object
    count)."""
    nobj = 1 if far else rnd.choice([0, 0, 1, 2, 3, 5, 8, 12])
    length = sum(c * c for c in d) ** 0.5 or 1.0
    u = [c / length for c in d]
    objs, regions, script = [], [], []
    tris2, xz2, y2, blocks = [], [], [], []
    draw = rnd.choice([0, 1])
    for i in range(nobj):
        o = bytearray(rnd.getrandbits(8) for _ in range(0xA0))
        t = rnd.uniform(-span * 0.2, span * 1.2)
        centre = [start[k] + u[k] * t + rnd.uniform(-100, 100) for k in range(3)]
        if rnd.random() < 0.2:
            centre = [rnd.uniform(-span, span) for _ in range(3)]
        if far:
            centre = [0.0, 0.0, 0.0]
        o[0x10:0x16] = halves_be([clamp16(c) for c in centre])
        o[0x50:0x54] = halves_be([rnd.choice([50, 300, 1500, 4000]), rnd.choice([0, 100, 2000, 5000])])
        o[0x6E] = 1 if rnd.random() < 0.1 else 0
        o[0x4F] = rnd.choice([0x00, 0x00, 0x00, 0x20, 0x40, 0x60, 0x9F])
        if far:
            o[0x6E] = o[0x4F] = 0
        o[0x70] &= 0xFE  # no per-frame vertices
        o[0x4E] = 0xFF  # the identity matrix: the source vertices are world positions
        o[0x6F] &= 0x7F
        ntri = 1 if far else rnd.choice([1, 2, 4, 8])
        first = len(tris2)
        nv = 3 * ntri
        verts = []
        for _ in range(ntri):
            p = [centre[k] + rnd.uniform(-300, 300) for k in range(3)] if rnd.random() < 0.4 else \
                [start[k] + u[k] * rnd.uniform(-100, span) for k in range(3)]
            verts += tri_across(rnd, p, rnd.choice([10, 80, 400]), span)
        if far:  # a slanted triangle across the x axis near the origin
            verts = [[-2000, -600, -600], [2000, -600, 600], [0, 900, 0]]
        for k in range(ntri):
            tri = verts[3 * k:3 * k + 3]
            tris2.append([16 * (3 * k), 16 * (3 * k + 1), 16 * (3 * k + 2)])
            b, yb = bounds_of(rnd, tri)
            xz2.append(b)
            y2.append(yb)
        o[0x16:0x18] = nv.to_bytes(2, "big")
        o[0x56:0x5A] = halves_be([ntri, first])
        o[0x28:0x2C] = words_be([SRC + 0x800 * i])
        o[0x40:0x48] = words_be([rnd.getrandbits(32), 0 if rnd.random() < 0.4 else MATS2 + 4 * first])
        vbytes = b"".join(halves_be(v) + bytes(10) for v in verts)
        if far or rnd.random() < 0.7:  # a vertex block already exists
            blocks.append(OWN + 0x800 * i)
            regions.append(Region(vbytes, addr=OWN + 0x800 * i, layout="h"))
        else:
            blocks.append(0)
            regions.append(Region(vbytes, addr=SRC + 0x800 * i, layout="h"))
            script.append(ALLOC + 0x800 * len(script))
        objs.append(o)
    for k in range(len(script)):
        regions.append(Region(bytes(rnd.getrandbits(8) for _ in range(0x800)), addr=ALLOC + 0x800 * k, layout="h",
                              out=True))
    regions += [Region(o, addr=OBJECTS + 0xA0 * i, layout=OBJECT_LAYOUT) for i, o in enumerate(objs)]
    ntri2 = max(1, len(tris2))
    identity = [f2b(1.0 if r == c else 0.0) for _ in range(2) for r in range(4) for c in range(4)]
    regions += [Region(words_be([w for t in tris2 for w in t]) or bytes(4), addr=TRIS2),
                Region(halves_be([c for b in xz2 for c in b]) or bytes(8), addr=XZ2, layout="h", out=True),
                Region(halves_be([c for b in y2 for c in b]) or bytes(4), addr=YB2, layout="h", out=True),
                Region(words_be([rnd.getrandbits(32) for _ in range(ntri2)]), addr=MATS2),
                Region(words_be(blocks) or bytes(4), addr=BLOCKS, out=True),
                Region(bytes(nobj or 1), addr=DELAYS, layout="b", out=True),
                Region(words_be([OBJECTS]), name="db_Object_array"),
                Region(words_be([nobj]), name="gWorldObjectCount"),
                Region(words_be([BLOCKS]), name="gObjectBlocks"),
                Region(words_be([DELAYS]), name="gObjectBlockDelays"),
                Region(bytes([draw]), name="gDrawBufferIndex", layout="b"),
                Region(words_be(identity), name="gObjectIdentityMtxs"),
                Region(bytes([0xA5]) * 0x50, name="gSurfSetA", layout="h", out=True),
                Region(bytes([0x5A]) * 0x10, name="gSurfSetB", layout="h", out=True)]
    return regions, script, nobj, len(tris2)


def one_case(rnd, n):
    """Case n of the generated cases, from the generator's state at its start."""
    span = rnd.choice([500, 2000, 8000, 30000])
    start = [rnd.uniform(-span, span) for _ in range(3)]
    if rnd.random() < 0.04:
        start[rnd.choice([0, 2])] = rnd.choice([1e15, -1e15, span * 1.5])  # outside the tree
    d = direction(rnd)
    special = n % 50
    if special == 3:
        # A hit farther than 2^32 (the default maxDist is 2^48): a start near 2^33 on the x axis, a ray along x
        # back toward an object's triangle near the origin. Its cull test gives a discriminant of exactly 0.
        sign = rnd.choice([1.0, -1.0])
        start = [sign * rnd.uniform(4.4e9, 1.6e10), rnd.uniform(-50, 50), rnd.uniform(-50, 50)]
        d = [-sign * rnd.uniform(0.5, 2.0), 0.0, 0.0]
    args = [f2b(c) for c in start + d]
    note = "a start beyond 2^32" if special == 3 else ""
    if special == 0:
        args[3:6] = [0x00000000, 0x00000000, 0x80000000]  # a zero direction: the result is 0
    elif special == 1:
        args[3:6] = [0x80000000, 0x00000000, 0x00000000]  # dx -0.0: $a3 is not 0, the N64 goes on (and traps)
    elif special == 2:
        args[3] = 0x80000000  # dx -0.0 with dy or dz: an ordinary ray
    elif special != 3 and rnd.random() < 0.06:
        args[rnd.randrange(6)] = rnd.choice(TRAP_FLOATS)
        note = "a trap float"
    ntri = rnd.choice([1, 5, 20, 60, 200, 300])
    tris = make_tris(rnd, start, d, ntri, span)
    half = 32768 if span > 16000 else span * 2
    shape = rnd.getrandbits(32)  # the tree's shape comes from its own generator, so that it can be built twice
    bxz, by = map(list, zip(*[bounds_of(rnd, t) for t in tris]))
    target = None
    if (args[3] == 0 and d[2] != 0 and args[5] == f2b(d[2]) and all(abs(b2f(a)) < 1e9 for a in args[:3])
            and rnd.random() < 0.6):
        leaf = first_leaf(make_tree(random.Random(shape), bxz, half)[2], b2f(args[0]), b2f(args[2]))
        if leaf is not None:
            # The walk's distance test at its limit: maxDist is the distance to the first exit point, so the
            # original stops there (!(d < maxDist)). A triangle across the ray 5 units past the leaf's edge,
            # nearer than maxDist, is hit only if the walk goes on.
            target = exit_distance(leaf, args[2], d[2])
            zc = leaf[1] + leaf[2] + 5 if d[2] > 0 else leaf[1] - leaf[2] - 5
            x0, y0 = clamp16(b2f(args[0])), clamp16(b2f(args[1]))
            tri = [[x0 - 50, y0 - 50, zc], [x0 + 50, y0 - 50, zc], [x0, y0 + 50, zc]]
            tris.append(tri)
            bxz.append([x0 - 50, zc, x0 + 50, zc])
            by.append([y0 - 50, y0 + 50])
            ntri += 1
    verts = [c for t in tris for v in t for c in v]
    tree, root, rootnode = make_tree(random.Random(shape), bxz, half)
    objr, script, nobj, ntri2 = make_objects(rnd, start, d, span, far=special == 3)
    maxd = rnd.choice([0, 0, 0, 0x7F800000, f2b(rnd.uniform(10, span)), f2b(rnd.uniform(1, 50))])
    if target is not None:
        maxd = target
    if special == 3:
        maxd = 0
    outs = [0 if rnd.random() < 0.15 else OUTS + off for off in OUT_OFFSETS]
    if outs[1] == 0 and nobj:
        outs[7] = 0  # the C stops on an object hit with outTri NULL and outSurface set
    regions = [Region(halves_be(verts), addr=VERTS, layout="h"),
               Region(words_be([VERTS + 6 * (3 * i + k) for i in range(ntri) for k in range(3)]), addr=TRIS),
               Region(halves_be([c for b in bxz for c in b]), addr=XZ, layout="h"),
               Region(halves_be([c for b in by for c in b]), addr=YB, layout="h"),
               Region(words_be([rnd.getrandbits(32) for _ in range(ntri)]), addr=MATS),
               Region(words_be([MATS]), name="gMeshTriMaterials"),
               Region(words_be([TRIS, rnd.getrandbits(32), TRIS2, rnd.getrandbits(32)]), name="gMapTriTables"),
               Region(words_be([XZ, rnd.getrandbits(32), XZ2, rnd.getrandbits(32)]), name="gMapTriXZBounds"),
               Region(words_be([YB, rnd.getrandbits(32), YB2, rnd.getrandbits(32)]), name="gMapTriYBounds"),
               Region(words_be([root, 0, rnd.getrandbits(32), 0]), name="gMapQuadTrees"),
               Region(words_be([ntri, 0, ntri2, 0]), name="gMapTriCounts"),
               Region(bytes([0xA5]) * 0x30, addr=OUTS, layout=OUT_LAYOUT, out=True)]
    regions += [Region(words_be([0xDEADBEEF]), name=c, out=True) for c in CURRENT]
    regions += tree + objr + callees.regions(script, 2 + nobj)
    return Case(args + outs[:2] + outs[2:] + [maxd], regions,
               note="%d triangles, %d objects, maxDist %08X%s" % (ntri, nobj, maxd, ", " + note if note else ""))



# Fixed cases: cases of `--count 20` that only a compiler's move of a float operation fails (keepFloat and maytrap;
# port/docs/research/hasm-equiv.md, "Fixed cases and the deep run"). Each row is (n, words, start, reason): case n of
# the generated cases, which starts after random.Random(spec name) has given `words` 32-bit words, and the bits of
# its start (x, y, z). Their own generator makes them again from that point, so the generated cases do not change.
# In each case y is infinite.
FIXED = [
    (4221, 29730295, [0xC4541D21, 0x7F800000, 0xC5F782D5],
     "GCC Release without keepFloat"),
    (5546, 38762290, [0x41EF9434, 0xFF800000, 0x445066AA],
     "GCC Release without keepFloat"),
    (6632, 46165411, [0x442E1B76, 0xFF800000, 0xC4F0B43B],
     "GCC Release without keepFloat"),
    (8585, 59553411, [0x46BD8F6F, 0x7F800000, 0x466CC4D2],
     "GCC Release without keepFloat"),
    (9639, 67043577, [0xC37AB6F9, 0x7F800000, 0x4423A140],
     "Clang Release without maytrap"),
    (15274, 105743517, [0x45B7323A, 0xFF800000, 0xC6BF8FE9],
     "Clang Release without maytrap"),
    (17339, 119684359, [0x4336A8B7, 0xFF800000, 0x44701BC5],
     "Clang Release without maytrap"),
    (19276, 133152025, [0xC3D2F84F, 0xFF800000, 0x445E369E],
     "Clang Release without maytrap"),
    (21249, 147151264, [0xC5720492, 0x7F800000, 0x4688FAE7],
     "GCC Release without keepFloat"),
    (28871, 199556690, [0x4438E231, 0x7F800000, 0x449AC03B],
     "GCC Release without keepFloat"),
    (31782, 219836192, [0xC60175FB, 0xFF800000, 0x469AE33D],
     "GCC Release without keepFloat"),
]


def fixed_cases(generated):
    """The fixed cases that are not among the first `generated` cases."""
    rnd, at = random.Random(SPECS[0].name), 0
    for n, words, start, reason in FIXED:
        if n < generated:
            continue
        while at < words:  # getrandbits(32 * k) takes exactly k words of the generator
            k = min(words - at, 1 << 20)
            rnd.getrandbits(32 * k)
            at += k
        copy = random.Random()
        copy.setstate(rnd.getstate())
        case = one_case(copy, n)
        if case.args[:3] != start:  # a change of one_case or its helpers makes other cases from these rows
            raise ValueError("rayworld: fixed case %d is not the case of its row" % n)
        case.note += ", fixed case %d: %s" % (n, reason)
        yield case


def cases(rnd, count):
    for n in range(2000 * count):
        yield one_case(rnd, n)
    yield from fixed_cases(2000 * count)


SPECS = [Spec("collision_castRayWorld", ["f"] * 6 + ["i"] * 8 + ["f"], "i", cases,
              cover=["collision_castRayWorld", "func_150ACB28", "func_150ACB50", "func_150ACBD8", "func_150ACBF8",
                     "func_150ACE08", "func_150ACEC4", "func_150AD264", "func_150AD2F4", "collision_testRayMapTri",
                     "func_150AD6E8", "func_150AD750"],
              callees=["collision_selectMap", "allocate_memory", "heap_free"])]
