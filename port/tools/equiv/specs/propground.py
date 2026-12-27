"""collision_gatherPropGroundTris (conker/src/game/Collision/PropGround/propground.s) against
port/src/asm/propground.c and the triangle test in port/src/asm/shared.c."""
from gen import words_be
from harness import Case, Region, Spec
from groundquery import SENTINEL, halves_be, make_mesh, query
from proptris import PT_OBJECT_LAYOUT

SPECS = []


# collision_gatherPropGroundTris (PropGround/propground.s, with the triangle test of groundquery.s) ---------------
PG = 0x80700000
PG_OBJECTS, PG_PROPS, PG_BLOCKS, PG_TRIS, PG_BOUNDS, PG_VERTS = (PG, PG + 0x1000, PG + 0x1100, PG + 0x2000,
                                                                 PG + 0x8000, PG + 0x10000)


def prop_ground_cases(rnd, count):
    for _ in range(2000 * count):
        nobj = rnd.randint(1, 6)
        objs, tri_words, bounds, all_verts, all_bounds, regions = [], [], [], [], [], []
        blocks = []
        for i in range(nobj):
            verts, tris, b = make_mesh(rnd) if rnd.random() < 0.9 else ([], [], [])
            if len(tris) > 60:
                verts, tris, b = verts[:0], [], []
            o = bytearray(rnd.getrandbits(8) for _ in range(0xA0))
            o[0x56:0x5A] = halves_be([len(tris), len(tri_words) // 3])
            objs.append(o)
            # the triangles hold byte offsets of the vertices from the object's block
            tri_words += [6 * k for t in tris for k in t]
            bounds += [c for bb in b for c in bb]
            all_verts += verts
            all_bounds += b
            block = 0 if rnd.random() < 0.15 else PG_VERTS + 0x2000 * i + rnd.choice([0, 2, 0x1000])
            blocks.append(block)
            if block:
                regions.append(Region(halves_be([c for v in verts for c in v]) or b"\0\0", addr=block, layout="h"))
        props = [rnd.randrange(nobj) for _ in range(rnd.randint(1, 6))]
        n = 0 if rnd.random() < 0.03 else len(props)
        x, z = query(rnd, all_verts, all_bounds)
        regions += [Region(o, addr=PG_OBJECTS + 0xA0 * i, layout=PT_OBJECT_LAYOUT) for i, o in enumerate(objs)]
        regions += [Region(halves_be(props), addr=PG_PROPS, layout="h"),
                    Region(words_be(blocks), addr=PG_BLOCKS),
                    Region(words_be(tri_words) or bytes(4), addr=PG_TRIS),
                    Region(halves_be(bounds) or bytes(2), addr=PG_BOUNDS, layout="h"),
                    Region(words_be([PG_TRIS]), name="gCurMapTris"),
                    Region(words_be([PG_BOUNDS]), name="gCurMapTriXZBounds"),
                    Region(words_be([PG_OBJECTS]), name="db_Object_array"),
                    Region(words_be([PG_BLOCKS]), name="gObjectBlocks"),
                    Region(SENTINEL, name="gGroundCandidates", out=True)]
        yield Case([x, z, n, PG_PROPS], regions, note="%d objects, %d entries, %d triangles" % (
            nobj, n, len(tri_words) // 3))


SPECS.append(Spec("collision_gatherPropGroundTris", ["i"] * 4, "i", prop_ground_cases,
                  cover=["collision_gatherPropGroundTris", "D_150A44DC", ".L150A3BAC", "func_150A3CBC",
                         "collision_groundQueryReturn"],
                  unreachable={"collision_groundQueryReturn": [0x60, 0x64]}, div0_reported=True))
