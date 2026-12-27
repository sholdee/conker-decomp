"""view_testCylinderInView and collision_findPropsBelow (conker/src/game/View/CylinderInView/cylinderinview.s) against
port/src/asm/cylinderinview.c.

view_testCylinderInView: each case has a view matrix, the side planes of a RenderView (frustumPlanes at 0x88), gDefaultNear and a cylinder.
To reach every test, a case often sets row 3 of the matrix so that the depth, the view-space x or the view-space y
lands on a chosen value: at a plane, just inside or outside it, at 0 (the result 1), at a half (rounding), or out
of the 32-bit range (cvt.w.s traps, on the path that returns 0 too). In the exact cases every value is a small
integer or a half, so the depth meets a bound exactly. Some cases make depth + radius, or the conversion, which the
original computes on a path that returns 0, the only operation that raises a flag or traps.

collision_findPropsBelow: a call of collision_findPropsInBox(x, z, groups, 0, x, z, -10000, y). Each case has a point,
a height y and world objects near the point. The fixed cases put objects at both bounds of the height range, with
y at, below and above -10000, and at the ends of the 32-bit and 16-bit ranges. The C version is void, as the headers
declare it, so the spec compares the lists and *groups, not $v0 (collision_resolveMapWalls reads $v0; see
callees.collision_findPropsBelow and spec wallcollide)."""
from fpu import f2b
from gen import FLOAT_EDGES, INT_EDGES, words_be
from groundquery import halves_be
from harness import Case, Region, Spec
from propboxquery import GROUPS, box_regions, make_object, passes, s16
from propquery import object_at
from specs.rayworld import TRAP_FLOATS

VIEW, MTX = 0x80790000, 0x80791000


def cylinder_cases(rnd, count):
    for _ in range(1500 * count):
        exact = rnd.random() < 0.3
        if exact:
            pick = lambda: float(rnd.choice([0, 1, -1, 0.5, -0.5, 2, 0]))  # noqa: E731
            coord = lambda: float(rnd.randint(-40, 40))  # noqa: E731
        else:
            pick = lambda: rnd.uniform(-1, 1)  # noqa: E731
            coord = lambda: rnd.uniform(-3000, 3000)  # noqa: E731
        m = [[pick() for _ in range(4)] for _ in range(4)]
        x, y, z = coord(), coord(), coord()
        radius = float(rnd.randint(0, 20)) if exact else rnd.uniform(0, 400)
        height = float(rnd.randint(0, 20)) if exact else rnd.uniform(0, 400)
        near = float(rnd.choice([0, 1, 10])) if exact else rnd.uniform(0, 50)
        far = float(rnd.randint(50, 200)) if exact else rnd.uniform(500, 20000)
        if rnd.random() < 0.05:  # far enough that a depth out of the 32-bit range reaches cvt.w.s
            far = rnd.choice([1e10, 3e9, 2.2e9])
        planes = [[pick() for _ in range(3)] for _ in range(4)]
        for p in planes:
            p[2] = -abs(p[2]) if rnd.random() < 0.8 else p[2]  # most planes face the view, so that later tests run
        for j in range(4):
            m[3][j] = rnd.uniform(-2000, 2000) if not exact else coord()

        def aim(col, target):  # row 3 so that column col of the product is about target
            part = m[0][col] * x + m[1][col] * y + m[2][col] * z
            m[3][col] = target - part

        k = rnd.random()
        if k < 0.75:
            depth = rnd.choice([-near + radius, -near + radius + rnd.choice([1, -1, 0.5]), -far - radius,
                                -far - radius + rnd.choice([1, -1, 0.5]), -(near + far) / 2, 0.0, 0.5, -0.5, -1.5,
                                0.25, rnd.choice([1, -1]) * rnd.choice([3e9, 2.2e9, 2147483520.0]),
                                rnd.uniform(-far, -near)])
            aim(2, depth)
            if rnd.random() < 0.7:
                aim(0, rnd.choice([0.0, radius, -radius, rnd.uniform(-500, 500)]))
                aim(1, rnd.choice([0.0, height, -height, rnd.uniform(-500, 500)]))
        if rnd.random() < 0.04:  # depth - radius exact, depth + radius not (2^24 + 1) or past the range (3e38 * 2)
            m[0][2] = m[1][2] = m[2][2] = 0.0
            m[3][2], radius = rnd.choice([(2.0 ** 24, 1.0), (3e38, 3e38), (-2.0 ** 24 - 2, 1.0)])
        if rnd.random() < 0.04:  # all exact up to the last plane, which fails: only the conversion raises a flag
            m = [[0.0] * 4 for _ in range(4)]
            m[3][2], far, near, radius, height = rnd.choice([(-2.5, 100.0, 0.0, 1.0, 1.0), (-3e9, 1e10, 0.0, 1.0, 1.0)])
            planes = [[0.0, 0.0, -1.0], [0.0, 0.0, -1.0], [0.0, 0.0, -1.0], [0.0, 0.0, 1.0]]
        mw = [f2b(v) for row in m for v in row]
        pw = [f2b(v) for p in planes for v in p]
        args = [VIEW, MTX] + [f2b(v) for v in (x, y, z, radius, height, far)]
        near_w = f2b(near)
        if rnd.random() < 0.06:  # a trap float, or an edge, in one input
            what = rnd.randrange(3)
            bad = rnd.choice(TRAP_FLOATS + FLOAT_EDGES)
            if what == 0:
                args[2 + rnd.randrange(6)] = bad
            elif what == 1:
                mw[rnd.randrange(16)] = bad
            else:
                near_w = bad
        regions = [Region(words_be(pw), addr=VIEW + 0x88),
                   Region(words_be(mw), addr=MTX),
                   Region(words_be([near_w]), name="gDefaultNear")]
        yield Case(args, regions, note="exact" if exact else "")


SPECS = [Spec("view_testCylinderInView", ["i", "i", "f", "f", "f", "f", "f", "f"], "i", cylinder_cases,
              cover=["view_testCylinderInView", "func_150A64B8"],
              cover_end={"func_150A64B8": (".L150A64C0", 0)})]


# collision_findPropsBelow ---------------------------------------------------------------------------------------
def below_case(x, z, y, objects, note):
    return Case([x & 0xFFFFFFFF, z & 0xFFFFFFFF, GROUPS, y & 0xFFFFFFFF], box_regions(objects), note=note)


def below_cases(rnd, count):
    x, z = 211, -5
    for y in (-10001, -10000, -9999, -9998, 0, 499, 500, 501):
        objects = [
            object_at(x, -10001, z),  # never listed: the routine needs -10000 < -10001 + 1 (the radius)
            object_at(x, -10000, z),  # listed if -10001 < y
            object_at(x, 499, z),  # listed if 498 < y
            object_at(x, 500, z),  # listed if 499 < y
            object_at(x, 32767, z, status=0x40),  # group B ignores y
            object_at(x, -32768, z, status=0x60),  # so does a kind other than 0x20
            object_at(x, 0, z, status=0x20),  # kind 0x20 is never listed
            object_at(x + 1, 0, z),  # the point is outside the X range (x + 1 - 1, x + 1 + 1)
            object_at(x, 0, z - 1),
        ]
        yield below_case(x, z, y, objects, "bounds of y = %d" % y)
    yield below_case(0, 0, 0, [], "no world objects")
    for y in INT_EDGES:
        y = y - (1 << 32) if y >= 1 << 31 else y
        for x, z in ((-32768, 32767), (32767, -32768)):
            objects = [object_at(x, 0, z), object_at(x, -32768, z), object_at(x, 32767, z),
                       object_at(x, 0, z, status=0x40)]
            yield below_case(x, z, y, objects, "y = %d at the signed X/Z limits" % y)

    for _ in range(600 * count):
        x, z = (rnd.choice([-32768, 32767, 0]) if rnd.random() < 0.05 else rnd.randint(-2000, 2000) for _ in range(2))
        if rnd.random() < 0.85:
            y = rnd.choice([-10001, -10000, -9999, rnd.randint(-12000, 3000), rnd.randint(-12000, 3000)])
        else:
            y = rnd.choice(INT_EDGES)
            y = y - (1 << 32) if y >= 1 << 31 else y
        middle = (y - 10000) // 2 if -(1 << 20) < y < 1 << 20 else rnd.randint(-10000, 3000)
        n = rnd.choice([0, 1, 2, 5, 20]) if rnd.random() < 0.7 else rnd.randint(41, 100)
        objs = [make_object(rnd, (x, s16(middle), z)) for _ in range(n)]
        if n > 40 and rnd.random() < 0.6:  # a crowd over the point: list A runs past its 40 entries into list B
            for o in objs:
                o[0x10:0x16] = halves_be([s16(x), s16(middle), s16(z)])
                o[0x50:0x54] = halves_be([0x7FFF, 0x7FFF])
                o[0x4F] = (o[0x4F] & 0x9F) | (0 if rnd.random() < 0.85 else rnd.choice([0x40, 0x60]))
        a = b = 0
        for o in objs:  # keep to the lists' 48 entries, past which the N64 writes other .bss
            k = passes(o, x, z, x, z, -10000, y)
            if (k == "A" and a == 48) or (k == "B" and b == 8):
                o[0x6E] = 1
            elif k:
                a, b = a + (k == "A"), b + (k == "B")
        yield below_case(x, z, y, objs, "%d objects, %d in A, %d in B" % (n, a, b))


SPECS.append(Spec("collision_findPropsBelow", ["i"] * 4, "v", below_cases))
