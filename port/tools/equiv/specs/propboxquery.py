"""collision_findPropsInBox and collision_applyCameraZoneVisibility
(conker/src/game/Collision/PropBoxQuery/propboxquery.s) against port/src/asm/propboxquery.c."""
from gen import INT_EDGES, words_be
from harness import Case, Region, Spec
from groundquery import ARENA, halves_be

SPECS = []


# collision_findPropsInBox (PropBoxQuery/propboxquery.s) ---------------------------------------------------------
OBJECTS, GROUPS = ARENA + 0x40000, ARENA + 0x3FF00
OBJECT_LAYOUT = "b16,h3,b58,h2,b76"  # WorldObject: x, y, z at 0x10 and the radii at 0x50; the rest as bytes


def s16(v):
    return max(-32768, min(32767, v))


def make_object(rnd, near):
    o = bytearray(rnd.getrandbits(8) for _ in range(0xA0))
    o[0x6E] = 0 if rnd.random() < 0.85 else rnd.choice([1, 2, 0xFF])
    o[0x4F] = (o[0x4F] & 0x9F) | rnd.choice([0, 0, 0, 0x20, 0x40, 0x60])
    span = rnd.choice([16, 300, 32767])
    pos = [s16(c + rnd.randint(-span, span)) for c in near]
    radii = [rnd.choice([0, 1, 5, 50, 300, 0x7FFF, 0xFFFF]) if rnd.random() < 0.3 else rnd.randint(0, 400)
             for _ in range(2)]
    o[0x10:0x16] = halves_be(pos)
    o[0x50:0x54] = halves_be(radii)
    return o


def passes(o, x, z, ix, iz, miny, maxy):
    """Which list the object goes into (A, B or None), as the routine decides it."""
    h = [int.from_bytes(o[k:k + 2], "big", signed=True) for k in (0x10, 0x12, 0x14)]
    rxz, ry = int.from_bytes(o[0x50:0x52], "big"), int.from_bytes(o[0x52:0x54], "big")
    kind = o[0x4F] & 0x60
    if o[0x6E] or kind == 0x20:
        return None
    if not (h[0] - rxz < ix and x < h[0] + rxz and h[2] - rxz < iz and z < h[2] + rxz):
        return None
    if not o[0x4F] & 0x40 and not (h[1] - ry < maxy and miny < h[1] + ry):
        return None
    return "B" if kind else "A"


def box_regions(objects):
    regions = [Region(obj, addr=OBJECTS + 0xA0 * i, layout=OBJECT_LAYOUT) for i, obj in enumerate(objects)]
    return regions + [Region(words_be([OBJECTS]), name="db_Object_array"),
                      Region(words_be([len(objects)]), name="gWorldObjectCount"),
                      Region(bytes([0xA5]) * 0x50, name="gSurfSetA", layout="h", out=True),
                      Region(bytes([0x5A]) * 0x10, name="gSurfSetB", layout="h", out=True),
                      Region(words_be([0xDEADBEEF]), addr=GROUPS, out=True)]


def box_cases(rnd, count):
    for _ in range(2000 * count):
        x, z = (rnd.choice([-32768, 32767, 0]) if rnd.random() < 0.05 else rnd.randint(-2000, 2000) for _ in range(2))
        ix, iz = (c + rnd.choice([0, 0, 1, 10, 200, -5]) for c in (x, z))
        if rnd.random() < 0.05:
            ix, iz = rnd.choice(INT_EDGES), rnd.choice(INT_EDGES)
            ix, iz = (c - (1 << 32) if c >= 1 << 31 else c for c in (ix, iz))
        miny = rnd.randint(-3000, 3000) if rnd.random() < 0.9 else rnd.choice([-(1 << 31), (1 << 31) - 1])
        maxy = miny + rnd.choice([0, 1, 100, 2000]) if rnd.random() < 0.9 else rnd.choice([-(1 << 31), (1 << 31) - 1])
        n = rnd.choice([0, 1, 2, 5, 20]) if rnd.random() < 0.7 else rnd.randint(41, 100)
        objs = [make_object(rnd, (x, (miny + maxy) // 2 if abs(maxy - miny) < 1 << 20 else 0, z)) for _ in range(n)]
        if n > 40 and rnd.random() < 0.6:  # a crowd over the box: list A runs past its 40 entries into list B
            for o in objs:
                o[0x10:0x16] = halves_be([s16(x), s16((miny + maxy) // 2) if abs(maxy - miny) < 1 << 20 else 0, s16(z)])
                o[0x50:0x54] = halves_be([0x7FFF, 0x7FFF])
                o[0x4F] = (o[0x4F] & 0x9F) | (0 if rnd.random() < 0.85 else rnd.choice([0x40, 0x60]))
        group = rnd.choice([0, 0, rnd.randint(0, n + 1), 0xFFFF])
        a = b = 0
        for i, o in enumerate(objs):  # keep to the lists' 48 entries, past which the N64 writes other .bss
            k = passes(o, x, z, ix, iz, miny, maxy) if i != group - 1 else None
            if (k == "A" and a == 48) or (k == "B" and b == 8):
                o[0x6E] = 1
            elif k:
                a, b = a + (k == "A"), b + (k == "B")
        regions = box_regions(objs)
        yield Case([x & 0xFFFFFFFF, z & 0xFFFFFFFF, GROUPS, group, ix & 0xFFFFFFFF, iz & 0xFFFFFFFF,
                    miny & 0xFFFFFFFF, maxy & 0xFFFFFFFF], regions, note="%d objects, %d in A, %d in B" % (n, a, b))


SPECS.append(Spec("collision_findPropsInBox", ["i"] * 8, "i", box_cases,
                  cover=["collision_findPropsInBox", "func_150A66FC"],
                  cover_end={"func_150A66FC": ("collision_applyCameraZoneVisibility", 0)}))


# collision_applyCameraZoneVisibility (PropBoxQuery/propboxquery.s) -----------------------------------------------
# The zone rows are a bit stream coded with a code tree (func_150183D0 sets D_800BE5D0, D_800BE5D4 and
# gBitmapCodeTree). Each case builds a code tree of three-halfword records, a table of rows, a random stream, and a
# quad tree whose links point forward, so that every walk ends.
ZV = 0x80780000
ZV_STREAM, ZV_TABLE, ZV_TREE, ZV_NODES = ZV, ZV + 0x20000, ZV + 0x21000, ZV + 0x22000


def zv_code_tree(rnd):
    """Records in a random order: a symbol (0 or more), or a branch (negative) with the byte offsets of its two
    subtrees from the tree's start. The root is record 0; it can be a symbol, so that no bit is read."""
    nleaves = rnd.choice([1, 2, 2, 3, 5, 8, 12, 20])
    recs, slots = [], list(range(2 * nleaves - 1))
    rnd.shuffle(slots[1:])

    def build(n):
        k = slots[len(recs)]
        recs.append(None)
        i = len(recs) - 1
        if n == 1:
            recs[i] = (k, [rnd.choice([rnd.randint(0, 0xFF), rnd.randint(0, 0x7FFF), 0, 0xFF]), 0, 0])
        else:
            left = rnd.randint(1, n - 1)
            a = build(left)
            b = build(n - left)
            recs[i] = (k, [rnd.choice([-1, -0x8000, -rnd.randint(1, 0x7FFF)]), 6 * a, 6 * b])
        return k

    build(nleaves)
    out = [0] * (3 * len(recs))
    for k, r in recs:
        out[3 * k:3 * k + 3] = r
    return out


def zv_nodes(rnd):
    """A threaded quad tree: each node links forward by its child (0xC) or its next sibling (0x4), or ends. Nodes
    with both links take the child; some have only a sibling, and the last has neither."""
    n = rnd.choice([1, 2, 7, 8, 9, 16, 17, rnd.randint(1, 60)])
    nodes = []
    for i in range(n):
        f = [rnd.getrandbits(16) for _ in range(7)]
        f[2] = f[6] = 0
        if i + 1 < n:
            to = 14 * rnd.randint(1, min(3, n - 1 - i))  # skips some nodes, which the walk does not change
            kind = rnd.random()
            if kind < 0.4:
                f[6] = to
            elif kind < 0.8:
                f[2] = to
            else:
                f[6] = to
                f[2] = 14 * rnd.randint(1, 5) * rnd.choice([1, -1])  # not taken: the child goes first
        nodes += f
    return nodes


def zone_vis_cases(rnd, count):
    for _ in range(1500 * count):
        index = rnd.randint(0, 3)
        zones = [rnd.randint(0, 7) for _ in range(4)]
        table, rows = [], []
        for z in range(8):
            off = rnd.choice([0, rnd.randint(1, 0x7F00), rnd.randint(0x8000, 0xFFE0), 0xFFE0])
            bit = rnd.choice([0, 7, rnd.randint(0, 7), rnd.randint(0, 7), rnd.randint(8, 40)])
            table += [off, bit]
            rows.append(off)
        stream_on = rnd.random() > 0.05
        regions = [Region(halves_be(zones), name="gViewCameraZones", layout="h"),
                   Region(words_be([ZV_STREAM if stream_on else 0]), name="D_800BE5D0"),
                   Region(words_be([ZV_TABLE]), name="D_800BE5D4"),
                   Region(words_be([ZV_TREE]), name="gBitmapCodeTree"),
                   Region(halves_be(table), addr=ZV_TABLE, layout="h"),
                   Region(halves_be(zv_code_tree(rnd)), addr=ZV_TREE, layout="h")]
        regions.append(Region(bytes(rnd.getrandbits(8) for _ in range(0x20)), addr=ZV_STREAM + rows[zones[index]],
                              layout="b"))
        tree = 0 if rnd.random() < 0.05 else ZV_NODES
        regions += [Region(words_be([tree]), name="gCurMapQuadTree"),
                    Region(halves_be(zv_nodes(rnd)), addr=ZV_NODES, layout="h", out=True)]
        yield Case([index], regions, note="index %d, zone %d" % (index, zones[index]))


SPECS.append(Spec("collision_applyCameraZoneVisibility", ["i"], "v", zone_vis_cases,
                  cover=["collision_applyCameraZoneVisibility", "func_150A67D0"]))
