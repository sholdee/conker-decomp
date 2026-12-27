"""Compare the ledge outputs and the shared wall state written by the US routine."""
import math

import callees
from fpu import f2b
from gen import words_be
from harness import Case, Region, Spec
from specs.rayworld import BLOCKS, DELAYS, OBJECTS, OBJECT_LAYOUT
from specs.wallcollide import (ACTOR_LAYOUT, BOX, FRAME, LEAF2, MATS, MOVEMENT_OBJ, TRIS, VERTS, XZ, YB,
                               actor_bytes, halves_be)

LEDGE = ("gLedgeX", "gLedgeZ", "gLedgeHeight1", "gLedgeHeight2", "gLedgeAngle1", "gLedgeAngle2")
MATERIAL = 0x0E000000


def outputs(rnd):
    return [Region(words_be([rnd.getrandbits(32)]), name=name, out=True) for name in (*BOX, *LEDGE)] + [
        Region(halves_be(list(range(2, 27))), name="gActorTouchedObject", layout="h", out=True)]


def floor(x0, x1, z0, z1, y, edge_twist=0, reverse=False):
    vertices = [(x0, y, z0), (x1, y, z0 + edge_twist), (x0, y, z1)]
    return vertices[::-1] if reverse else vertices


def static_case(rnd, tris, note, *, start=(0.0, 0.0, 0.0), target=(0.0, 2.0, 0.0), theta=0.0,
                mask=MATERIAL, yspd=0.0, half_size=(12, 24), height=160.0, map_id=0, block=True):
    slot = rnd.randrange(25)
    actor = actor_bytes(rnd, start, f2b(yspd))
    actor[0x40:0x44] = words_be([f2b(theta)])
    actor_region = bytearray(26 * 0x32C)
    actor_region[slot * 0x32C:(slot + 1) * 0x32C] = actor
    mesh = [VERTS + 6 * i for i in range(3 * len(tris))]
    vertices = [c for tri in tris for vertex in tri for c in vertex]
    triangle_stream = b"\x80\x00" + bytes([1] * (len(tris) - 1)) if tris else b""
    radians = theta * math.pi / 180.0
    args = [f2b(v) for v in target] + [MOVEMENT_OBJ + slot * 0x32C, 0]
    rs = outputs(rnd) + [
        Region(actor_region, name="movement_obj", layout=",".join([ACTOR_LAYOUT] * 26), out=True),
        Region(words_be([0]), addr=FRAME + 0x64),
        Region(words_be([map_id]), name="gCurMap"),
        Region(words_be([f2b(height)]), name="gProbeHeight"),
        Region(words_be([0]), name="gProbeMidHeight"),
        Region(words_be([TRIS]), name="gCurMapTris", out=True),
        Region(words_be([XZ]), name="gCurMapTriXZBounds"),
        Region(words_be([YB]), name="gCurMapTriYBounds"),
        Region(words_be([LEAF2]), name="gCurMapQuadTree"),
        Region(words_be([MATS]), name="gMeshTriMaterials"),
        Region(halves_be([0, 0, 0, 512, 0, 0, 0]) + triangle_stream + b"\0", addr=LEAF2, layout="h7,b*"),
    ]
    if tris:
        rs += [Region(halves_be(vertices), addr=VERTS, layout="h"), Region(words_be(mesh), addr=TRIS),
               Region(halves_be([-700, -700, 700, 700] * len(tris)), addr=XZ, layout="h"),
               Region(halves_be([-700, 700] * len(tris)), addr=YB, layout="h"),
               Region(words_be([mask] * len(tris)), addr=MATS)]
    script = [4, (half_size[0] << 16) | half_size[1], f2b(math.sin(radians)), f2b(math.cos(radians))]
    if map_id == 2:
        obj = bytearray(0xA0)
        obj[0x16:0x18] = halves_be([3 * len(tris)])
        obj[0x50:0x54] = halves_be([500, 500])
        obj[0x56:0x58] = halves_be([len(tris)])
        rs += [Region(obj, addr=OBJECTS, layout=OBJECT_LAYOUT),
               Region(words_be([OBJECTS]), name="db_Object_array"),
               Region(words_be([bool(tris)]), name="gWorldObjectCount"),
               Region(words_be([VERTS if block else 0]), addr=BLOCKS, out=True),
               Region(bytes(1), addr=DELAYS, layout="b", out=True),
               Region(words_be([BLOCKS]), name="gObjectBlocks"),
               Region(words_be([DELAYS]), name="gObjectBlockDelays"),
               Region(bytes(1), name="gDrawBufferIndex", layout="b"),
               Region(bytes([0xA5]) * 0x50, name="gSurfSetA", layout="h", out=True),
               Region(bytes([0x5A]) * 0x10, name="gSurfSetB", layout="h", out=True)]
        for region in rs:
            if region.addr == TRIS:
                region.data = words_be([addr - VERTS for addr in mesh])
            elif region.addr == LEAF2:
                region.data = halves_be([0, 0, 0, 512, 0, 0, 0]) + bytes([1] * len(tris)) + b"\0"
        if tris and not block:
            script.insert(2, 0)  # allocate_memory accepts failure in mode 2
    script += [f2b(0.625)] * len(tris)
    return Case(args, rs + callees.regions(script, 6 + len(tris)), note=note)


def cases(rnd, count):
    yield static_case(rnd, [], "upward velocity preserves touched flag", yspd=1.0)
    yield static_case(rnd, [], "negative-zero velocity starts the probe", yspd=-0.0)
    for reverse in (False, True):
        for z in (-12, 12):
            yield static_case(rnd, [floor(-12, 30, z, z + 90, 65, reverse=reverse)],
                              f"crossing z={z} reverse={reverse}")
    yield static_case(rnd, [floor(-12, 30, 12, 102, 65)], "material rejected", mask=0x06000000)
    for y in (63, 64, 65, 66, 67, 140):
        yield static_case(rnd, [floor(-12, 30, -12, 100, y, reverse=True)], f"height {y}")
    edge = [(-100, 65, 25), (100, 65, 25), (0, 65, 130)]
    yield static_case(rnd, [edge[::-1]], "edge farther than the 21-unit circle")
    yield static_case(rnd, [], "prop map with no active objects", map_id=2)
    for block in (True, False):
        yield static_case(rnd, [floor(-27, 30, -12, -88, 65, reverse=False)],
                          f"prop map, vertex block exists={block}", map_id=2, block=block)
    for i in range(320 * count):
        triangles = []
        for _ in range(rnd.randrange(1, 7)):
            x0, x1 = sorted(rnd.sample(range(-70, 71), 2))
            z0, z1 = rnd.choices(range(-60, 61), k=2)
            triangles.append(floor(x0, x1, z0, z1, rnd.choice([62, 64, 65, 66, 68]),
                                   edge_twist=rnd.choice([0, 0, -2, 1, 15]), reverse=rnd.choice([False, True])))
        yield static_case(rnd, triangles, "nearby ledge triangles", theta=rnd.choice([0, 0, 15, -45, 90]),
                          map_id=i & 1)


SPECS = [Spec("collision_findLedge", ["f", "f", "f", "i", "i"], "v", cases,
              cover_end={"collision_findLedge": ("D_150AC9B0", 8)},
              # The projected point and slope make the discriminant 4 * (1 + slope^2) * 441 in exact arithmetic.
              # At this point the distance is below 256 and the slope magnitude is below 4. Rounding keeps it positive.
              unreachable={"collision_findLedge": [0x150AC890 - 0x150AC3E4]},
              callees=["actor_computeSize", "collision_findPropsBelow", "math_setTestBox",
                                 "allocate_memory", "heap_free", "sinf", "cosf", "math_atan2"])]
