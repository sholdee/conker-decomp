"""collision_gatherActorGroundTris (conker/src/game/Collision/ActorGround/actorground.s) against
port/src/asm/actorground.c and the triangle test in port/src/asm/shared.c."""
from gen import words_be
from harness import Case, Region, Spec
from groundquery import SENTINEL, halves_be, make_mesh, query

SPECS = []


# collision_gatherActorGroundTris (ActorGround/actorground.s, with the triangle test of groundquery.s) -----------
AG = 0x80740000
AG_TRIS, AG_VERTS, AG_BOUNDS = AG, AG + 0x10000, AG + 0x30000
ACTOR_SIZE = 0x32C


def actor_ground_cases(rnd, count):
    for _ in range(2000 * count):
        nmodels = rnd.randint(1, 4)
        models = rnd.sample(range(187), nmodels)
        tri_counts, tri_ptrs = [0] * 187, [0] * 187
        meshes, regions = {}, []
        for k, mid in enumerate(models):
            verts, tris, bounds = make_mesh(rnd)
            if len(tris) > 60:
                verts, tris, bounds = verts[:0], [], []
            meshes[mid] = (verts, tris, bounds)
            tri_counts[mid] = len(tris)
            tri_ptrs[mid] = AG_TRIS + 0x1000 * k
            regions.append(Region(words_be([6 * i for t in tris for i in t]) or bytes(4), addr=tri_ptrs[mid]))
        actors = bytearray(rnd.getrandbits(8) for _ in range(26 * ACTOR_SIZE))
        all_verts, all_bounds = [], []
        for slot in range(26):
            a = slot * ACTOR_SIZE
            mid = rnd.choice(models)
            verts, tris, bounds = meshes[mid]
            active = rnd.random() < 0.3
            # the model id at 0x4, repeated through its word: the word layout then keeps it in place on the host
            actors[a + 4:a + 8] = bytes([mid]) * 4
            if not active:  # skipped: type 0, no flag 0x4000, no hit vertices, or no hit boxes
                way = rnd.randrange(4)
                if way == 0:
                    actors[a:a + 4] = bytes(4)
                else:
                    actors[a:a + 4] = words_be([rnd.getrandbits(32) | 1])
                    flags = int.from_bytes(actors[a + 0xF8:a + 0xFC], "big")
                    flags = flags & ~0x4000 if way == 1 else flags | 0x4000
                    actors[a + 0xF8:a + 0xFC] = words_be([flags])
                    if way == 2:
                        actors[a + 0x264:a + 0x268] = bytes(4)
                    elif way == 3:
                        actors[a + 0x264:a + 0x26C] = words_be([AG_VERTS + 0x1000 * slot, 0])
                continue
            actors[a:a + 4] = words_be([rnd.choice([1, 2, 0x80000000, rnd.getrandbits(32) | 1])])
            flags = rnd.getrandbits(32) | 0x4000
            vbase = 0 if rnd.random() < 0.05 else AG_VERTS + 0x1000 * slot + rnd.choice([0, 2])
            bbase = 0 if rnd.random() < 0.05 else AG_BOUNDS + 0x400 * slot
            actors[a + 0xF8:a + 0xFC] = words_be([flags])
            actors[a + 0x264:a + 0x26C] = words_be([vbase, bbase])
            # each actor's own vertices and bounds, from the model's, moved
            dx, dz = rnd.choice([0, 0, rnd.randint(-500, 500)]), rnd.choice([0, rnd.randint(-500, 500)])
            v2 = [(max(-32768, min(32767, x + dx)), y, max(-32768, min(32767, z + dz))) for x, y, z in verts]
            b2 = [[max(-32768, min(32767, c + (dx if i % 2 == 0 else dz))) for i, c in enumerate(b)] for b in bounds]
            if vbase:
                regions.append(Region(halves_be([c for v in v2 for c in v]) or b"\0\0", addr=vbase, layout="h"))
            if bbase:
                regions.append(Region(halves_be([c for b in b2 for c in b]) or b"\0\0", addr=bbase, layout="h"))
            all_verts += v2
            all_bounds += b2
        x, z = query(rnd, all_verts, all_bounds)
        current = rnd.choice([0, 0, 1, rnd.randint(1, 26), 26, 27, 0xFF])
        regions += [Region(bytes(actors), name="movement_obj"),
                    Region(bytes([current]), name="gCurrentActorSlot", layout="b"),
                    Region(halves_be(tri_counts), name="gModelTriCounts", layout="h"),
                    Region(words_be(tri_ptrs), name="gModelTris"),
                    Region(SENTINEL, name="gGroundCandidates", out=True)]
        yield Case([x, z], regions, note="%d models, current slot %d" % (nmodels, current))


SPECS.append(Spec("collision_gatherActorGroundTris", ["i", "i"], "i", actor_ground_cases,
                  # its own return at .L150A5080, not collision_groundQueryReturn
                  cover=["collision_gatherActorGroundTris", "D_150A5070", ".L150A3BAC", "func_150A3CBC"],
                  div0_reported=True))
