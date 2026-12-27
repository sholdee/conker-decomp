"""collision_setCurMap and collision_transformPropTris (conker/src/game/Collision/PropTris/proptris.s) against
port/src/asm/proptris.c."""
from gen import words_be
from harness import Case, Region, Spec
from groundquery import halves_be

TABLES = ["gMapTriTables", "gMapTriXZBounds", "gMapTriYBounds", "gMapQuadTrees", "gMapTriCounts"]
CURRENT = ["gCurMapTris", "gCurMapTriXZBounds", "gCurMapTriYBounds", "gCurMapQuadTree", "gCurMapTriCount",
           "gCurMap"]


def cases(rnd, count):
    for _ in range(100 * count):
        regions = [Region(words_be([rnd.getrandbits(32) for _ in range(4)]), name=n) for n in TABLES]
        regions += [Region(words_be([0xDEADBEEF]), name=n, out=True) for n in CURRENT]
        yield Case([rnd.randint(0, 3)], regions)


SPECS = [Spec("collision_setCurMap", ["i"], "v", cases)]


# collision_transformPropTris (PropTris/proptris.s) ---------------------------------------------------------------
# It calls the C functions allocate_memory and heap_free: their models are in callees.py, and each case's script
# gives the results of allocate_memory, in order (one output block per entry of the list, or NULL).
import callees  # noqa: E402
from fpu import f2b  # noqa: E402

PT = 0x80600000
PT_OBJECTS, PT_PROPS, PT_BLOCKS, PT_DELAYS = PT, PT + 0x1000, PT + 0x1100, PT + 0x1200
PT_TRIS, PT_XZ, PT_Y = PT + 0x2000, PT + 0x4000, PT + 0x6000
PT_SRC, PT_FRAME, PT_OUT = PT + 0x10000, PT + 0x30000, PT + 0x60000
PT_OBJECT_LAYOUT = "w4,h4,w8,b30,h2,b70"  # WorldObject: angles, x y z numVertices, yOffset to zScale, firstTri
MAX_TRI = 256
# Float inputs that trap on the N64: MIPS quiet and signaling NaN, infinities, denormals, and 1e30, whose
# products take cvt.w.s out of the 32-bit range. -0.0 does not trap.
PT_TRAP_FLOATS = [0x7FBFFFFF, 0x7FC00000, 0x7F800000, 0xFF800000, 0x00000001, 0x807FFFFF, 0x80000000, 0x7149F2CA]
PT_FLOAT_FIELDS = [0x0, 0x4, 0x8, 0x18, 0x2C, 0x30, 0x34]


def pt_float(rnd, pick, edges):
    return f2b(rnd.choice(edges) if rnd.random() < 0.25 else pick())


def pt_verts(rnd, n):
    out = bytearray()
    for _ in range(n):
        span = 32767 if rnd.random() < 0.05 else 2000
        out += halves_be([rnd.randint(-span, span) for _ in range(3)]) + bytes(rnd.getrandbits(8) for _ in range(10))
    return out


def pt_object(rnd, i, nverts):
    o = bytearray(rnd.getrandbits(8) for _ in range(0xA0))
    angle = lambda: rnd.uniform(-400, 400)  # noqa: E731
    o[0:12] = words_be([pt_float(rnd, angle, [0.0, 90.0, 180.0, -90.0, 360.0, 45.0]) for _ in range(3)])
    o[0x10:0x16] = halves_be([rnd.randint(-5000, 5000) if rnd.random() < 0.9 else rnd.choice([-32768, 32767])
                              for _ in range(3)])
    o[0x16:0x18] = nverts.to_bytes(2, "big")
    o[0x18:0x1C] = words_be([pt_float(rnd, lambda: rnd.uniform(-100, 100), [0.0, 0.5])])
    o[0x20:0x2C] = words_be([PT_FRAME + 0x1000 * (2 * i), PT_FRAME + 0x1000 * (2 * i + 1), PT_SRC + 0x1000 * i])
    o[0x2C:0x38] = words_be([pt_float(rnd, lambda: rnd.uniform(0.05, 4), [1.0, 0.0, -1.0, 2.0]) for _ in range(3)])
    o[0x4E] = rnd.choice([0, 1, 2, 3, 3, 0xFF, 0xFF, 101])
    ntris = rnd.choice([1, 1, 2, 5, 20])
    o[0x56:0x5A] = halves_be([ntris, rnd.randint(0, MAX_TRI - ntris)])
    o[0x6F] = rnd.getrandbits(8) if rnd.random() < 0.4 else o[0x6F] & 0x7F
    o[0x70] = rnd.getrandbits(8) if rnd.random() < 0.4 else o[0x70] & 0xFE
    return o


def pt_tris(rnd, objs):
    """MeshTri entries: byte offsets of three vertices. An object's triangles use its own vertex count; where the
    ranges of two objects overlap, the smaller count wins, so every offset fits both."""
    limit = [None] * MAX_TRI
    for o in objs:
        n = int.from_bytes(o[0x16:0x18], "big")
        first, count = int.from_bytes(o[0x58:0x5A], "big"), int.from_bytes(o[0x56:0x58], "big")
        for t in range(first, first + count):
            limit[t] = n if limit[t] is None else min(limit[t], n)
    words = []
    for n in limit:
        n = n or 1
        a = rnd.randrange(n)
        b = a if rnd.random() < 0.1 else rnd.randrange(n)
        c = b if rnd.random() < 0.1 else rnd.randrange(n)  # the same vertex twice: the bounds loop runs once
        words += [16 * a, 16 * b, 16 * c]
    return words_be(words)


def prop_tri_cases(rnd, count):
    for _ in range(1500 * count):
        nobj = rnd.randint(1, 10)
        nverts = [rnd.choice([1, 3, 4, 12, 40]) for _ in range(nobj)]
        objs = [pt_object(rnd, i, n) for i, n in enumerate(nverts)]
        props = [rnd.randrange(nobj) for _ in range(rnd.randint(1, 10))]
        n = 0 if rnd.random() < 0.02 else len(props)
        temporary = rnd.choice([0, 0, 1, 0x80000000])
        blocks = [0 if rnd.random() < 0.8 else rnd.getrandbits(32) | 1 for _ in range(nobj)]
        # allocate_memory: an output block per entry, or NULL. A NULL with temporary != 0 is outside the contract:
        # the original then writes the vertices at address 0.
        script = [0 if temporary == 0 and rnd.random() < 0.1 else PT_OUT + 0x1000 * k for k in range(len(props))]
        draw = rnd.choice([0, 1])
        identity = [f2b(rnd.uniform(-2, 2)) for _ in range(32)]
        trap = rnd.random() < 0.08
        if trap:
            word = rnd.choice(PT_TRAP_FLOATS).to_bytes(4, "big")
            if rnd.random() < 0.25:
                identity[rnd.randrange(32)] = int.from_bytes(word, "big")
            else:
                k = rnd.choice(PT_FLOAT_FIELDS)
                rnd.choice(objs)[k:k + 4] = word
        regions = [Region(o, addr=PT_OBJECTS + 0xA0 * i, layout=PT_OBJECT_LAYOUT) for i, o in enumerate(objs)]
        for i, nv in enumerate(nverts):
            regions.append(Region(pt_verts(rnd, nv), addr=PT_SRC + 0x1000 * i, layout="h"))
            if objs[i][0x70] & 1:
                regions.append(Region(pt_verts(rnd, nv), addr=PT_FRAME + 0x1000 * (2 * i + draw), layout="h"))
        regions += [Region(bytes(rnd.getrandbits(8) for _ in range(0x280)), addr=PT_OUT + 0x1000 * k, layout="h",
                           out=True) for k in range(len(props))]
        regions += [Region(halves_be(props), addr=PT_PROPS, layout="h"),
                    Region(words_be(blocks), addr=PT_BLOCKS, out=True),
                    Region(bytes(rnd.getrandbits(8) for _ in range(nobj)), addr=PT_DELAYS, layout="b", out=True),
                    Region(pt_tris(rnd, objs), addr=PT_TRIS),
                    Region(bytes([0xA5]) * (8 * MAX_TRI), addr=PT_XZ, layout="h", out=True),
                    Region(bytes([0x5A]) * (4 * MAX_TRI), addr=PT_Y, layout="h", out=True),
                    Region(words_be([PT_XZ]), name="gCurMapTriXZBounds"),
                    Region(words_be([PT_Y]), name="gCurMapTriYBounds"),
                    Region(words_be([PT_TRIS]), name="gCurMapTris"),
                    Region(words_be([PT_BLOCKS]), name="gObjectBlocks"),
                    Region(words_be([PT_OBJECTS]), name="db_Object_array"),
                    Region(words_be([PT_DELAYS]), name="gObjectBlockDelays"),
                    Region(bytes([draw]), name="gDrawBufferIndex", layout="b"),
                    Region(words_be(identity), name="gObjectIdentityMtxs")]
        regions += callees.regions(script, 2 * len(props))
        yield Case([n, PT_PROPS, temporary], regions,
                   note="%d objects, %d entries, temporary %X%s" % (nobj, n, temporary, ", a trap float" if trap else ""))


SPECS.append(Spec("collision_transformPropTris", ["i", "i", "i"], "v", prop_tri_cases,
                  cover=["collision_transformPropTris", "func_150A4670", "func_150A47E8", "func_150A47FC",
                         "func_150A4898"],
                  callees=["allocate_memory", "heap_free"]))
