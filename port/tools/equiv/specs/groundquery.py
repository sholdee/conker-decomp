"""collision_gatherGroundTris and collision_getTriHeightAt (conker/src/game/Collision/GroundQuery/groundquery.s) against
port/src/asm/groundquery.c and the triangle test in port/src/asm/shared.c.

collision_getTriHeightAt: Each case has a triangle and a point (x, z). The triangle is nine halfwords at `tri` (the
game's path: the reference attract run passes tri in each of its 1,093 calls), or, with tri NULL, three pointers to
vertices. The point is often an integer or a half near the triangle, so that it lands on an edge, on a vertex z or
on a rounding tie. Some cases have ties of z between vertices, a doubleword of tri with only one halfword set (or
none), a y range that clamps the height, or a triangle of one z (the last division is then by 0). The trap inputs:
NaN, denormal and infinite x or z, and values out of the 32-bit range (cvt.w.s traps). An x near -2^31 or 2^31 makes
the `sub` of the distance to an edge overflow, and the original traps."""
from fpu import f2b
from gen import FLOAT_EDGES, INT_EDGES, words_be
from harness import Case, Region, Spec

SPECS = []


# collision_gatherGroundTris (GroundQuery/groundquery.s, with its scan of every triangle at .L150A4A94 in
# proptris.s) ------------------------------------------------------------------------------------------------------
ARENA = 0x80500000
VERTS, TRIS, BOUNDS, NODES, LEAVES = ARENA, ARENA + 0x10000, ARENA + 0x20000, ARENA + 0x30000, ARENA + 0x31000
LEAF_SPACE = 0x400
SENTINEL = bytes([0xA5]) * (40 * 16)
COORD_EDGES = [-32768, 32767, 0, -1, 1, -32767, 32766]


def halves_be(hs):
    return b"".join((h & 0xFFFF).to_bytes(2, "big") for h in hs)


def make_mesh(rnd):
    """Triangles as vertex index triples, the vertices (x, y, z), and the x/z bounds of each triangle."""
    span = rnd.choice([8, 64, 64, 300, 2000, 32767])
    shape = rnd.random()
    n = rnd.choice([0, 1, 2, 3, 5, 12, 40, 60, 300]) if shape > 0.15 else rnd.choice([45, 60])

    def coord():
        if rnd.random() < 0.05:
            return rnd.choice(COORD_EDGES)
        return rnd.randint(-span, span)

    verts, tris = [], []
    for _ in range(n):
        if shape <= 0.15:  # a stack of large triangles over the origin: more than 40 candidates
            base = len(verts)
            y = coord()
            verts += [(-span - rnd.randint(0, 9), y, -span - rnd.randint(0, 9)),
                      (span + rnd.randint(0, 9), y + rnd.randint(-3, 3), -span),
                      (rnd.randint(-3, 3), y, span + rnd.randint(0, 9))]
            tris.append((base, base + 1, base + 2))
            continue
        k = rnd.random()
        if verts and k < 0.3:  # share vertices with earlier triangles
            tri = [rnd.randrange(len(verts)) for _ in range(3)]
        else:
            tri = []
            for _ in range(3):
                verts.append((coord(), coord(), coord()))
                tri.append(len(verts) - 1)
            if k > 0.9:  # degenerate: two vertices at one z, or one vertex twice
                a, b = rnd.sample(range(3), 2)
                x, y, z = verts[tri[a]]
                verts[tri[b]] = (verts[tri[b]][0], verts[tri[b]][1], z) if rnd.random() < 0.5 else (x, y, z)
        tris.append(tuple(tri))
    verts = [tuple(max(-32768, min(32767, c)) for c in v) for v in verts]
    bounds = []
    for t in tris:
        xs, zs = [verts[i][0] for i in t], [verts[i][2] for i in t]
        b = [min(xs), min(zs), max(xs), max(zs)]
        if rnd.random() < 0.2:  # bounds that do not fit the triangle
            b = [c + rnd.randint(-20, 20) for c in b]
        bounds.append([max(-32768, min(32767, c)) for c in b])
    return verts, tris, bounds


def leaf_list(rnd, indices):
    """The leaf's list: the first index and each step of 0x80 or more as a halfword with bit 15 set, else the step
    as a byte; sometimes a halfword where a byte would do. A 0 byte ends it."""
    out, prev = bytearray(), None
    for i in sorted(set(indices)):
        if prev is None or i - prev >= 0x80 or rnd.random() < 0.1:
            out += (0x8000 | i).to_bytes(2, "big")
        else:
            out.append(i - prev)
        prev = i
    return bytes(out) + b"\0"


def make_tree(rnd, tris, bounds, x, z):
    """The quad tree's regions: the inner nodes in one region, each leaf (its node and its list) in its own."""
    inner, leaves = [], []  # inner: [fields]; leaves: (fields, list)

    def overlap(b, cx, cz, h):
        return b[0] <= cx + h and b[2] >= cx - h and b[1] <= cz + h and b[3] >= cz - h

    def build(cx, cz, h, depth):
        """Returns ("inner", index) or ("leaf", index)."""
        if depth == 0 or h < 2 or rnd.random() < 0.25:
            if rnd.random() < 0.8:
                idx = [i for i, b in enumerate(bounds) if overlap(b, cx, cz, h)]
            else:
                idx = [i for i in range(len(tris)) if rnd.random() < 0.5]
            leaves.append([rnd.getrandbits(16), rnd.getrandbits(16), 0, h & 0xFFFF, cx, cz, 0])
            leaves[-1].append(leaf_list(rnd, idx))
            return ("leaf", len(leaves) - 1)
        inner.append([rnd.getrandbits(16), rnd.getrandbits(16), 0, h & 0xFFFF, cx, cz, 0])
        me = len(inner) - 1
        q = h // 2
        kids = [build(cx + dx * q, cz + dz * q, q, depth - 1) for dx, dz in ((-1, -1), (1, -1), (-1, 1), (1, 1))]
        if rnd.random() < 0.1:
            rnd.shuffle(kids)
        inner[me].append(kids)
        return ("inner", me)

    k = rnd.random()
    center = (0, 0) if k < 0.4 else (rnd.randint(-100, 100), rnd.randint(-100, 100)) if k < 0.7 else \
        (max(-32768, min(32767, x)), max(-32768, min(32767, z)))
    half = rnd.choice([0x8000, 0x8000, 0x4000, 2000, 300, 64, 0xFFFF, 1])
    roots = [build(center[0], center[1], half, rnd.choice([0, 1, 2, 2]))]
    if rnd.random() < 0.15:  # a sibling of the root
        roots.append(build(rnd.randint(-3000, 3000), rnd.randint(-3000, 3000), rnd.choice([64, 2000]), 1))

    def addr(ref):
        kind, i = ref
        return NODES + 14 * i if kind == "inner" else LEAVES + LEAF_SPACE * i

    def fields(ref):
        kind, i = ref
        return inner[i] if kind == "inner" else leaves[i]

    def link(siblings):
        for k, ref in enumerate(siblings):
            f = fields(ref)
            f[2] = addr(siblings[k + 1]) - addr(ref) if k + 1 < len(siblings) else 0
            if ref[0] == "inner":
                f[6] = addr(f[7][0]) - addr(ref)
                link(f[7])

    link(roots)
    regions = []
    if inner:
        regions.append(Region(halves_be([h for f in inner for h in f[:7]]), addr=NODES, layout="h"))
    for i, f in enumerate(leaves):
        regions.append(Region(halves_be(f[:7]) + f[7], addr=LEAVES + LEAF_SPACE * i, layout="h7,b*"))
    return addr(roots[0]), regions


def query(rnd, verts, bounds):
    k = rnd.random()
    if bounds and k < 0.1:  # at the edge of a triangle's widened bounds
        b = rnd.choice(bounds)
        x = rnd.choice([b[0] - 3, b[0] - 2, b[2] + 2, b[2] + 3, rnd.randint(min(b[0], b[2]), max(b[0], b[2]))])
        z = rnd.choice([b[1] - 3, b[1] - 2, b[3] + 2, b[3] + 3, rnd.randint(min(b[1], b[3]), max(b[1], b[3]))])
        return x & 0xFFFFFFFF, z & 0xFFFFFFFF
    if verts and k < 0.5:  # at a vertex, or next to it: the edges meet there
        x, _, z = rnd.choice(verts)
        return (x + rnd.choice([0, 0, 1, -1])) & 0xFFFFFFFF, (z + rnd.choice([0, 0, 1, -1])) & 0xFFFFFFFF
    if k < 0.55:
        return rnd.choice(INT_EDGES), rnd.choice(INT_EDGES)
    if k < 0.6:
        return rnd.getrandbits(32), rnd.getrandbits(32)
    span = max([abs(c) for v in verts for c in (v[0], v[2])] + [8])
    return rnd.randint(-span, span) & 0xFFFFFFFF, rnd.randint(-span, span) & 0xFFFFFFFF


def ground_cases(rnd, count):
    for _ in range(3000 * count):
        verts, tris, bounds = make_mesh(rnd)
        x, z = query(rnd, verts, bounds)
        built = rnd.choice([0, 0, 1, 1, 1, 0x80, 0xFF])
        regions = [Region(halves_be([c for v in verts for c in v]), addr=VERTS, layout="h"),
                   Region(words_be([VERTS + 6 * i for t in tris for i in t]), addr=TRIS),
                   Region(halves_be([c for b in bounds for c in b]), addr=BOUNDS, layout="h"),
                   Region(bytes([built]), name="gMeshBuilt", layout="b"),
                   Region(words_be([TRIS]), name="gCurMapTris"),
                   Region(words_be([BOUNDS]), name="gCurMapTriXZBounds"),
                   Region(words_be([len(tris)]), name="gCurMapTriCount"),
                   Region(SENTINEL, name="gGroundCandidates", out=True),
                   Region(words_be([0x5A5A5A5A]), name="D_800D3584", out=True)]
        sx, sz = x - (1 << 32) if x >= 1 << 31 else x, z - (1 << 32) if z >= 1 << 31 else z
        root, tree = make_tree(rnd, tris, bounds, sx, sz)
        regions += tree + [Region(words_be([root]), name="gCurMapQuadTree")]
        yield Case([x, z], regions, note="%d triangles, mesh built %d" % (len(tris), built))


GROUND_COVER = ["collision_gatherGroundTris", "func_150A3B20", "D_150A3B88", ".L150A3BAC", "func_150A3CBC",
                "collision_groundQueryReturn", ".L150A4A94", "D_150A4AF4"]

SPECS.append(Spec("collision_gatherGroundTris", ["i", "i"], "i", ground_cases, cover=GROUND_COVER,
                  # .L150A3FBC: the early return of collision_getTriHeightAt, which follows
                  unreachable={"collision_groundQueryReturn": [0x60, 0x64]}, div0_reported=True,
                  # the scan of every triangle stores the caller's gp as each candidate's owner. No game code sets
                  # gp, and each game thread's context starts zeroed (its OSThread is in .bss), so gp is 0
                  entry_regs={"gp": 0}))


# collision_getTriHeightAt ---------------------------------------------------------------------------------------------
HT_TRI, HT_PTRS, HT_VERTS, HT_OUT = 0x80600000, 0x80601000, 0x80602000, 0x80603000
HT_SENTINEL = 0xA5A5A5A5
HT_SPANS = [1, 2, 3, 8, 40, 300, 2000, 32767]
HT_EXTREME = [-2.0 ** 31, 2.0 ** 31 - 128, -2.0 ** 31 + 128, 1.0e9, -1.0e9, 2.0 ** 30]




def clamp16(v):
    return max(-32768, min(32767, v))


def triangle(rnd):
    """Nine halfwords: x, y, z of three vertices."""
    span = rnd.choice(HT_SPANS)
    cx, cz = (0, 0) if rnd.random() < 0.5 else (rnd.randint(-30000, 30000), rnd.randint(-30000, 30000))
    vs = [[clamp16(cx + rnd.randint(-span, span)), clamp16(rnd.randint(-span, span) * rnd.choice([1, 1, 4, 64])),
           clamp16(cz + rnd.randint(-span, span))] for _ in range(3)]
    k = rnd.random()
    if k < 0.25:  # two vertices at one z, or all three
        a, b = rnd.sample(range(3), 2)
        vs[b][2] = vs[a][2]
        if k < 0.06:
            vs[3 - a - b][2] = vs[a][2]
    elif k < 0.3:  # one vertex twice
        a, b = rnd.sample(range(3), 2)
        vs[b] = list(vs[a])
    elif k < 0.35:  # coordinates at the 16-bit limits
        for v in vs:
            for i in range(3):
                if rnd.random() < 0.4:
                    v[i] = rnd.choice([-32768, 32767, -32767, 32766])
    if rnd.random() < 0.1:  # a doubleword with one halfword set, or none: the original tests 0-3 and 4-7
        hs = [c for v in vs for c in v]
        first = rnd.random() < 0.5
        lo, hi = (0, 4) if first else (4, 8)
        keep = rnd.choice([None] + list(range(lo, hi)))
        for i in range(lo, hi):
            if i != keep:
                hs[i] = 0
        vs = [hs[0:3], hs[3:6], hs[6:9]]
    return vs


def point(rnd, vs):
    """x and z as float bits: near the triangle (integers, halves and ties), anywhere, or a trap input."""
    xs, zs = [v[0] for v in vs], [v[2] for v in vs]

    def near(cs):
        k = rnd.random()
        if k < 0.35:
            return float(rnd.randint(min(cs) - 2, max(cs) + 2))
        if k < 0.5:
            return rnd.randint(min(cs) - 2, max(cs) + 2) + rnd.choice([0.5, -0.5, 0.25, 0.75, 0.4999999])
        if k < 0.6:
            return float(rnd.choice(cs) + rnd.choice([0, 0, 1, -1]))
        return rnd.uniform(min(cs) - 3, max(cs) + 3)

    out = []
    for cs in (xs, zs):
        k = rnd.random()
        if k < 0.04:
            out.append(rnd.choice(FLOAT_EDGES))
        elif k < 0.06:
            out.append(f2b(rnd.choice(HT_EXTREME)))
        else:
            out.append(f2b(near(cs)))
    return out


def height_cases(rnd, count):
    for _ in range(1500 * count):
        vs = triangle(rnd)
        x, z = point(rnd, vs)
        if rnd.random() < 0.04:  # far in x only: the distances to the edges overflow on the N64
            x = f2b(rnd.choice([-2.0 ** 31, 2.0 ** 31 - 128, -2.0 ** 31 + 256]))
        regions = [Region(words_be([HT_SENTINEL]), addr=HT_OUT, out=True)]
        if rnd.random() < 0.85:
            tri = HT_TRI + rnd.choice([0, 2, 6])  # ldl/ldr read any alignment
            regions.append(Region(halves_be([c for v in vs for c in v]), addr=tri, layout="h"))
            args = [x, z, rnd.choice([0, HT_PTRS, 0x12345678]), tri, HT_OUT]
            note = "tri"
        else:
            addrs = [HT_VERTS + 8 * i for i in range(3)]
            if rnd.random() < 0.1:  # one vertex twice, by pointer
                addrs[2] = addrs[0]
                vs[2] = vs[0]
            regions.append(Region(words_be(addrs), addr=HT_PTRS))
            for a, v in zip(addrs, vs):
                if a not in [r.addr for r in regions]:
                    regions.append(Region(halves_be(v), addr=a, layout="h"))
            args = [x, z, HT_PTRS, 0, HT_OUT]
            note = "triVerts"
        yield Case(args, regions, note=note)


SPECS += [Spec("collision_getTriHeightAt", ["f", "f", "i", "i", "i"], "i", height_cases,
              cover=["collision_getTriHeightAt", "func_150A40A8", "func_150A411C"], div0_reported=True,
              # .L150A43D8, the `jr $ra` after the routine's own return: only propground.s branches to it
              unreachable={"func_150A411C": [0x2BC]})]
