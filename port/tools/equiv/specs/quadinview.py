"""View/QuadInView/quadinview.s, including the epilogue shared by the visible and clipped paths."""
from fpu import GAME_FCR31, b2f, f2b
from gen import words_be
from harness import Case, Region, Spec

MTX = 0x80791000


def quad(mode, note, *, translation=(0, 0, -8), xyz=(0, 0, 0), width=0, height=0,
         near=1, far=64, slopes=(1, 1), matrix=None):
    if matrix is None:
        matrix = [float(i % 5 == 0) for i in range(16)]
        matrix[12:15] = translation
    regions = [Region(words_be(list(map(f2b, matrix))), addr=MTX),
               Region(words_be([f2b(near)]), name="gDefaultNear"),
               Region(words_be(list(map(f2b, slopes))), name="gFrustumSlopeX")]
    return Case([MTX, *map(f2b, (*xyz, width, height, far))], regions,
                fcr31=GAME_FCR31 | mode, note=note)


def cases(rnd, count):
    smallest = 2.0 ** -126
    adjacent = smallest + 2.0 ** -149
    for mode in range(4):
        # Depth eight, zero extents and unit slopes. Move one plane by one binary32 ULP.
        for i, field in enumerate(("near", "far", "+x", "-x", "+y", "-y")):
            for step in (-1, 0, 1):
                bound = b2f(f2b(8.0) + step)
                if i < 2:
                    opts = {field: bound}
                else:
                    pos = [0, 0, -8]
                    pos[(i - 2) // 2] = bound if i % 2 == 0 else -bound
                    opts = {"translation": pos}
                yield quad(mode, f"{field} at offset {step}", **opts)
        # Nonzero extents distinguish the two sides and the shared horizontal depth margin.
        half = b2f(0x3f3504f3)
        for step in (-1, 0, 1):
            for field, edge in (("near", 10), ("far", 6)):
                yield quad(mode, "depth plane with width", width=2, **{field: b2f(f2b(edge) + step)})
            for sign in (-1, 1):
                x = sign * b2f(f2b(2 * half) + step)
                y = sign * b2f(f2b(half) + step)
                yield quad(mode, "x extent and depth margin", translation=(x, 0, 0), near=0, width=1)
                yield quad(mode, "y extent", translation=(0, y, 0), near=0, height=1)
                yield quad(mode, "y uses width for depth margin", translation=(0, y, 0), near=0, width=1)
        for z in (-8.25, -8.5, -9.5, -0.5, 0, 0.5, 2**31, -(2**31 - 128), -2**31):
            # A large width keeps the side planes open for negative return values.
            yield quad(mode, "depth conversion", translation=(0, 0, z), width=2**33,
                       slopes=(0, 0), near=-2**32, far=2**32)
        yield quad(mode, "near rejection: delay slot alone inexact", translation=(0, 0, 2**24), width=1)
        yield quad(mode, "near rejection: delay slot alone overflows", translation=(0, 0, 2**127), width=2**127)
        # 1 - half is exact, while 1 + half in the rejected branch delay slot is inexact.
        yield quad(mode, "right rejects: delay slot alone inexact", translation=(1, 0, 0),
                   slopes=(4, 1), width=1, near=0)
        yield quad(mode, "top rejects: delay slot alone inexact", translation=(0, 1, 0),
                   slopes=(1, 4), height=1, near=0)
        yield quad(mode, "last plane rejects after inexact conversion", translation=(0, -9, -8.5))
        yield quad(mode, "last plane rejects after invalid conversion", translation=(0, -2**32, -2**31), far=2**32)
        for sign in (1, -1):
            for coefficient, coord in ((2**-64, 2**-64), (smallest, 1 - 2**-24),
                                       (smallest, 0.5), (smallest, 1)):
                matrix = [0.0] * 16
                matrix[2] = sign * coefficient
                yield quad(mode, "tiny signed depth product", matrix=matrix, xyz=(coord, 0, 0),
                           slopes=(0, 0), near=-1)
            for terms in ((adjacent, -smallest, 0, 0), (0, 0, adjacent, -smallest),
                          (adjacent, 0, 0, -smallest)):
                matrix = [0.0] * 16
                matrix[2::4] = [sign * v for v in terms]
                yield quad(mode, "tiny signed depth sum", matrix=matrix, xyz=(1, 1, 1), slopes=(0, 0), near=-1)
        # An early reject skips the poisoned later matrix column and conversion.
        matrix = [0.0] * 16
        matrix[0], matrix[14] = float("inf"), 1
        yield quad(mode, "unused column", matrix=matrix)
    # Preserve the input bits: a conversion through a Python float can quiet a NaN.
    for bad in (0x00000001, 0x7fbfffff, 0x7fc00000):
        for arg in (1, 4, 5, 6):
            case = quad(0, "exceptional operand")
            case.args[arg] = bad
            yield case
        case = quad(0, "exceptional near plane")
        case.regions[1] = Region(words_be([bad]), name="gDefaultNear")
        yield case
    for _ in range(300 * count):
        m = [rnd.uniform(-2, 2) for _ in range(12)] + [rnd.uniform(-400, 400) for _ in range(4)]
        yield quad(rnd.randrange(4), "transformed quad", matrix=m, xyz=[rnd.uniform(-200, 200) for _ in range(3)],
                   width=rnd.uniform(-25, 100), height=rnd.uniform(-25, 100), near=rnd.randrange(30),
                   far=rnd.randrange(100, 600), slopes=(rnd.uniform(-2, 2), rnd.uniform(-2, 2)))


SPECS = [Spec("view_getQuadViewDepth", ["i"] + ["f"] * 6, "i", cases,
              cover=["view_getQuadViewDepth", "func_150A6354"], cover_end={"func_150A6354": 0x150a6360})]
