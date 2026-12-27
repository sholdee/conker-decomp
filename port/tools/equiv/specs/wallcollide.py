"""collision_resolveMapWalls (conker/src/game/Collision/WallCollide/wallcollide.s) and math_triCubeOverlap
(Math/TriCube/tricube.s) against port/src/asm/wallcollide.c and port/src/asm/triboxoverlap.c
(port/docs/research/hasm-equiv.md, "collision_resolveMapWalls").

The routine jumps through code addresses that it stores in its own frame, and the interpreter runs those jumps from
the stored words. A case is one of the four maps:

- maps 0 and 1: a world mesh with walls across the move, floors and other triangles, and a quad tree over it;
- map 2: world objects (rayworld.make_objects), found by the original collision_findPropsInBox through the model of
  collision_findPropsBelow, given vertex blocks by collision_transformPropTris, and a quad tree whose leaf lists run
  over every object triangle;
- map 3: the actors of movement_obj with hit triangles of a few models.

The actor is a separate block (as the probes of the camera, the particles and the swarms) or an entry of movement_obj.
Its size, the probe heights and the flags D_800CBDD3, D_800CBDD4 and gWallProbeIsCamera vary. The frame words 0x64
and 0x144 that the original reads before it writes them are given with random contents: no result may depend on them.

One path is not given: map 2 with arg4 0 and a contact with an object other than object 0. There the original stores
the low byte of its frame word 0x144, which it never wrote in that call, into actor->touching_char, and the C stores the
last value that it wrote there (sWallSlot144). Map 2 cases with arg4 0 have one object, object 0.
"""
import random

import callees
from fpu import f2b
from gen import words_be
from harness import STACK, Case, Region, Spec
from specs.rayworld import (OBJECTS, OBJECT_LAYOUT, TRAP_FLOATS, bounds_of, clamp16, halves_be, make_objects, make_tree,
                            tri_across)

WC = 0x80600000
ACTOR, VERTS, TRIS, XZ, YB, MATS = WC, WC + 0x1000, WC + 0x8000, WC + 0xA000, WC + 0xC000, WC + 0xE000
LEAF2, CONTACTS = WC + 0x10000, WC + 0x11000
HITV, HITB, HITY, MODELS = WC + 0x20000, WC + 0x30000, WC + 0x38000, WC + 0x3C000
MOVEMENT_OBJ = 0x800CC2D0  # the US build's address (conker/symbol_addrs.us.txt)
FRAME = STACK - 0x268
ACTOR_LAYOUT = "w1,b4,w155,b4,w45"
CURRENT = ["gCurMapTris", "gCurMapTriXZBounds", "gCurMapTriYBounds", "gCurMapQuadTree"]
BOX = ["gTestBoxWidth", "gTestBoxHeight", "gTestBoxDepth", "gTestBoxHalfWidth", "gTestBoxHalfHeight",
       "gTestBoxHalfDepth", "gTestBoxHeightRatio", "gTestBoxDepthRatio", "gTriPlaneNormalX", "gTriPlaneNormalY",
       "gTriPlaneNormalZ", "gTriPlaneDist"]


def actor_bytes(rnd, pos, yspd):
    a = bytearray(rnd.getrandbits(8) for _ in range(0x32C))
    a[0x14:0x20] = words_be([f2b(c) for c in pos])
    a[0x20:0x24] = words_be([yspd])
    return a


def wall_tri(rnd, p, span):
    """A wall through p: vertical or leaning, across the move or along it."""
    s, h = rnd.choice([20, 60, 200, 600]), rnd.choice([30, 100, 400])
    ux, uz = rnd.uniform(-1, 1), rnd.uniform(-1, 1)
    lean = rnd.choice([0, 0, 0, 0.3, -0.3, 1.5])
    tri = [[p[0] - ux * s, p[1] - h, p[2] - uz * s], [p[0] + ux * s, p[1] - h, p[2] + uz * s],
           [p[0] + lean * uz * h, p[1] + h, p[2] - lean * ux * h]]
    if rnd.random() < 0.5:
        tri = [tri[1], tri[0], tri[2]]  # the other face
    return [[clamp16(max(-span, min(span, c))) for c in v] for v in tri]


def mesh_tris(rnd, start, target, n, span, size):
    tris = []
    for _ in range(n):
        t = rnd.uniform(-0.3, 1.3)
        p = [start[k] + (target[k] - start[k]) * t + rnd.uniform(-size, size) for k in range(3)]
        p[1] = start[1] + rnd.uniform(-size, size)
        k = rnd.random()
        if k < 0.6:
            tris.append(wall_tri(rnd, p, span))
        elif k < 0.8:
            tri = tri_across(rnd, p, rnd.choice([20, 200]), span)
            for v in tri:
                v[1] = clamp16(p[1] - rnd.choice([0, size, 2 * size]))  # a floor or a ceiling
            tris.append(tri)
        else:
            tris.append(tri_across(rnd, p, rnd.choice([20, 200, 800]), span))
    return tris


def leaf2(n, rnd):
    """Map 2's quad tree: one leaf (or a root with two leaves) whose list steps over every object triangle."""
    lst = bytes([1] * n) + b"\0"
    if len(lst) & 1:
        lst += b"\0"
    if rnd.random() < 0.7:
        return [Region(halves_be([0, 0, 0, 0x7FFF, 0, 0, 0]) + lst, addr=LEAF2, layout="h7,b*")], LEAF2
    second = LEAF2 + 0x200
    return [Region(halves_be([0, 0, 0, 0x7FFF, 0, 0, 16]) + bytes(2), addr=LEAF2 - 16, layout="h"),
            Region(halves_be([0, 0, second - LEAF2, 0x7FFF, 0, 0, 0]) + lst, addr=LEAF2, layout="h7,b*"),
            Region(halves_be([0, 0, 0, 0x7FFF, 0, 0, 0]) + lst, addr=second, layout="h7,b*")], LEAF2 - 16


def cases(rnd, count):
    for n in range(1500 * count):
        kind = n % 4
        span = rnd.choice([400, 2000, 8000])
        start = [rnd.uniform(-span, span), rnd.uniform(-300, 300), rnd.uniform(-span, span)]
        length = rnd.choice([0, 5, 30, 59, 61, 150, 400])
        move = [rnd.uniform(-1, 1), rnd.uniform(-0.3, 0.3), rnd.uniform(-1, 1)]
        norm = sum(c * c for c in move) ** 0.5 or 1.0
        target = [start[k] + move[k] / norm * length for k in range(3)]
        if rnd.random() < 0.05:
            target = [start[0], start[1] + rnd.uniform(-50, 50), start[2]]  # no move in x/z
        args = [f2b(c) for c in target]
        note = "map %d, move %g" % (kind, length)
        trap = rnd.random() < 0.03
        if trap:
            args[rnd.randrange(3)] = rnd.choice(TRAP_FLOATS)
            note += ", a trap float"
        height, width, depth = rnd.choice([0, 20, 60, 150]), rnd.choice([0, 10, 40, 90]), rnd.choice([1, 10, 40, 90])
        size = max(width, depth, 20)
        yspd = rnd.choice([0, f2b(3.0), f2b(-5.0), 0x80000000, f2b(rnd.uniform(-20, 20))])
        actor = actor_bytes(rnd, start, yspd)
        slot = rnd.randrange(25) if rnd.random() < 0.5 else None
        arg4 = rnd.choice([0, 1])
        script = [height & 0xFFFF, ((width & 0xFFFF) << 16) | (depth & 0xFFFF)]
        regions = [Region(words_be([rnd.getrandbits(32)]), addr=FRAME + 0x64),
                   Region(words_be([rnd.getrandbits(32)]), addr=FRAME + 0x144),
                   Region(words_be([kind]), name="gCurMap"),
                   Region(words_be([f2b(rnd.choice([40.0, 80.0, 120.0]))]), name="gProbeHeight"),
                   Region(words_be([f2b(rnd.choice([0.0, 20.0, 40.0]))]), name="gProbeMidHeight"),
                   Region(bytes([rnd.random() < 0.2]), name="gWallProbeIsCamera", layout="b"),
                   Region(bytes([rnd.random() < 0.2]), name="D_800CBDD3", layout="b"),
                   Region(bytes([rnd.random() < 0.2]), name="D_800CBDD4", layout="b", out=True)]
        regions += [Region(words_be([0xDEADBEEF]), name=b, out=True) for b in BOX]
        movement = bytearray(rnd.getrandbits(8) for _ in range(26 * 0x32C))
        for k in range(26):
            movement[k * 0x32C:k * 0x32C + 4] = words_be([0])  # no actor in the slot (map 3 fills some)
        if kind in (0, 1):
            ntri = rnd.choice([1, 4, 12, 40, 120])
            tris = mesh_tris(rnd, start, target, ntri, span, size)
            bxz, by = map(list, zip(*[bounds_of(rnd, t) for t in tris]))
            if ntri > 100 and rnd.random() < 0.5:  # more than 100 found: the list of found triangles is full
                for b in bxz:
                    b[:] = [-32768, -32768, 32767, 32767]
                by = [[-32768, 32767] for _ in by]
            fp = round(start[1])  # the routine's integer y: cvt.w.s of the actor's y, to nearest even
            for y in by:  # some y ranges exactly at the limits y + 200 and y - 200
                k = rnd.random()
                if k < 0.08:
                    y[0] = clamp16(fp + rnd.choice([199, 200]))
                elif k < 0.16:
                    y[1] = clamp16(fp - rnd.choice([199, 200]))
            tree, root, _ = make_tree(random.Random(rnd.getrandbits(32)), bxz, 32768 if span > 4000 else span * 2)
            verts = [c for t in tris for v in t for c in v]
            regions += tree + [
                Region(halves_be(verts), addr=VERTS, layout="h"),
                Region(words_be([VERTS + 6 * (3 * i + k) for i in range(ntri) for k in range(3)]), addr=TRIS),
                Region(halves_be([c for b in bxz for c in b]), addr=XZ, layout="h"),
                Region(halves_be([c for b in by for c in b]), addr=YB, layout="h"),
                Region(words_be([rnd.choice([0, 0x01000000, rnd.getrandbits(32)]) for _ in range(ntri)]), addr=MATS),
                Region(words_be([0 if rnd.random() < 0.2 else MATS]), name="gMeshTriMaterials"),
                Region(words_be([TRIS]), name="gCurMapTris", out=True),
                Region(words_be([XZ]), name="gCurMapTriXZBounds"),
                Region(words_be([YB]), name="gCurMapTriYBounds"),
                Region(words_be([root]), name="gCurMapQuadTree")]
        elif kind == 2:
            move_dir = [target[k] - start[k] for k in range(3)]
            objr, alloc, nobj, ntri2 = make_objects(rnd, start, move_dir if length else [1.0, 0.0, 0.0],
                                                    min(span, 800))
            if arg4 == 0 or slot is None:
                arg4, slot = (0, slot) if nobj <= 1 else (1, rnd.randrange(25))
            if nobj == 1 and alloc and rnd.random() < 0.5:
                alloc[0] = 0  # no block for the only object: the routine returns 0
            script += alloc
            for r in objr:
                if r.addr is not None and OBJECTS <= r.addr < OBJECTS + 0x2000:
                    r.out = True  # the contact sets bit 0x80 of object_status
            tree, root = leaf2(max(ntri2, 1), rnd)
            from specs.rayworld import TRIS2, XZ2, YB2, MATS2
            regions += objr + tree + [
                Region(words_be([TRIS2]), name="gCurMapTris", out=True),
                Region(words_be([XZ2]), name="gCurMapTriXZBounds"),
                Region(words_be([YB2]), name="gCurMapTriYBounds"),
                Region(words_be([root]), name="gCurMapQuadTree"),
                Region(words_be([0 if rnd.random() < 0.3 else MATS2]), name="gMeshTriMaterials"),
                Region(words_be([rnd.getrandbits(32) for _ in range(max(nobj, 1))]), addr=CONTACTS, out=True),
                Region(words_be([CONTACTS]), name="gWorldObjectContacts")]
        else:
            nmodels = rnd.choice([1, 2, 4])
            counts, model_words = [], []
            for mdl in range(nmodels):
                c = rnd.choice([1, 2, 5, 8])
                counts.append(c)
                model_words.append([6 * rnd.randrange(3 * c) for _ in range(3 * c)])
            tables = [MODELS + 0x100 * k for k in range(nmodels)]
            for k in range(25):
                if rnd.random() < 0.55:
                    a = k * 0x32C
                    mdl = rnd.randrange(nmodels)
                    movement[a:a + 4] = words_be([rnd.choice([1, 1, 1, 0])])
                    movement[a + 4:a + 8] = bytes([mdl] * 4)  # the byte at 0x4, in every byte of its word
                    movement[a + 0xF8:a + 0xFC] = words_be([0x4000 if rnd.random() < 0.85 else 0x200])
                    has = rnd.random() < 0.9
                    movement[a + 0x264:a + 0x270] = words_be(
                        [HITV + 0x200 * k if has else 0, HITB + 0x100 * k, HITY + 0x80 * k])
                    nv = 3 * counts[mdl]
                    centre = [start[i] + (target[i] - start[i]) * rnd.uniform(0, 1) + rnd.uniform(-size, size) * 2
                              for i in range(3)]
                    verts = []
                    for _ in range(counts[mdl]):
                        verts += wall_tri(rnd, centre, 32000)
                    vb = [c for v in verts[:nv] for c in v]
                    regions.append(Region(halves_be(vb + [0] * (0x100 - len(vb))), addr=HITV + 0x200 * k, layout="h"))
                    boxes, ys = [], []
                    for t in range(counts[mdl]):
                        b, y = bounds_of(rnd, [verts[(3 * t + j) % len(verts)] for j in range(3)])
                        boxes += b
                        ys += y
                    regions.append(Region(halves_be(boxes), addr=HITB + 0x100 * k, layout="h"))
                    regions.append(Region(halves_be(ys), addr=HITY + 0x80 * k, layout="h"))
            regions += [Region(words_be(w), addr=t) for w, t in zip(model_words, tables)]
            regions += [Region(words_be(tables + [0] * (187 - nmodels)), name="gModelTris"),
                        Region(halves_be(counts + [0] * (187 - nmodels)), name="gModelTriCounts", layout="h"),
                        Region(words_be([0xDEADBEEF]), name="gCurMapTris", out=True),
                        Region(words_be([0xDEADBEEF]), name="gCurMapQuadTree"),
                        Region(words_be([0]), name="gMeshTriMaterials")]
        if slot is not None:
            movement[slot * 0x32C:slot * 0x32C + 0x32C] = actor
            addr = MOVEMENT_OBJ + slot * 0x32C
        else:
            regions.append(Region(bytes(actor), addr=ACTOR, layout=ACTOR_LAYOUT, out=True))
            addr = ACTOR
        regions.append(Region(bytes(movement), name="movement_obj", layout=",".join([ACTOR_LAYOUT] * 26), out=True))
        regions += callees.regions(script, 40)
        yield Case(args + [addr, arg4], regions, note=note + ", actor %s, arg4 %d" % (
            "slot %d" % slot if slot is not None else "apart", arg4))


START = 0x150AB1F0
# The targets of the frame slots that only collision_findLedge stores: D_150AB40C to func_150AB540, and D_150AB60C to
# func_150AB644.
LEDGE_ONLY = list(range(0x150AB40C - START, 0x150AB4A8 - START, 4)) + list(range(0x150AB60C - START,
                                                                                0x150AB644 - START, 4))
SPECS = [Spec("collision_resolveMapWalls", ["f", "f", "f", "i", "i"], "i", cases,
              cover=["collision_resolveMapWalls", "math_triCubeOverlap"],
              cover_end={"collision_resolveMapWalls": ("collision_findLedge", 0),
                         "math_triCubeOverlap": ("func_150AAD84", 0x14)},
              unreachable={"collision_resolveMapWalls": LEDGE_ONLY},
              callees=["actor_computeSize", "collision_findPropsBelow", "math_setTestBox", "allocate_memory",
                       "heap_free"])]
