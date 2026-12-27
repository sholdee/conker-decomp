"""math_triBoxOverlap and its helpers (port/src/asm/triboxoverlap.c). The cases are the generators of the former
port/tests/tribox_check.py, unchanged: separating tests, edge crossings, integer ties, degenerate triangles,
coordinates on a face or a bevel plane, and triangles small enough that math_triBoxSign3 masks its signs."""
import random

from gen import b2f, f32, words_be
from harness import Case, Region, Spec

UNSET = 0xDEADBEEF
OUTPUTS = ["gTriPlaneNormalX", "gTriPlaneNormalY", "gTriPlaneNormalZ", "gTriPlaneDist"]
INPUTS = ["gTestBoxHalfWidth", "gTestBoxHalfHeight", "gTestBoxHalfDepth", "gTestBoxHeightRatio",
          "gTestBoxDepthRatio"]


def coord(rnd, h, own):
    kind = rnd.random()
    if kind < 0.15:
        return rnd.choice([own, -own, 0.0, 2 * own, -2 * own, h, -h])  # exactly on a face, or a tie elsewhere
    if kind < 0.45:
        return float(rnd.randint(int(-3 * h) - 1, int(3 * h) + 1))  # integers: many exact sums
    return rnd.uniform(-3 * h, 3 * h)


def small_integer_case(rnd):
    """A small box and a triangle on integer points: exact ties everywhere. A cross product component of
    exactly 1 tests the c.olt.s of math_triBoxSign3, and a diagonal denominator of exactly 0 tests the
    0.0001 that replaces it."""
    hx = float(rnd.randint(1, 4))
    hy = rnd.choice([hx, float(rnd.randint(1, 4))])
    hz = rnd.choice([hx, float(rnd.randint(1, 4))])
    n = int(3 * max(hx, hy, hz))
    v = [[float(rnd.randint(-n, n)) for _ in range(3)] for _ in range(3)]
    if rnd.random() < 0.3:
        for k in range(1, 3):  # a small triangle: cross product components near 1
            v[k] = [v[0][j] + rnd.choice([-1.0, 0.0, 1.0, 0.5]) for j in range(3)]
    return [f32(c) for p in v for c in p] + [f32(hx), f32(hy), f32(hz), f32(hy / hx), f32(hz / hx)]


def make_case(rnd):
    if rnd.random() < 0.3:
        return small_integer_case(rnd)
    hx = rnd.choice([rnd.uniform(0.5, 300), float(rnd.randint(1, 100)), 16.0])
    hy = rnd.choice([hx, rnd.uniform(0.5, 300), float(rnd.randint(1, 100))])
    hz = rnd.choice([hx, rnd.uniform(0.5, 300), float(rnd.randint(1, 100))])
    hx, hy, hz = (b2f(f32(v)) for v in (hx, hy, hz))
    # the ratios as math_setTestBox makes them (height / width, depth / width), and sometimes others
    hr = b2f(f32(hy / hx)) if rnd.random() < 0.8 else rnd.uniform(-2, 2)
    dr = b2f(f32(hz / hx)) if rnd.random() < 0.8 else rnd.uniform(-2, 2)
    h = max(hx, hy, hz)
    v = [[coord(rnd, h, own) for own in (hx, hy, hz)] for _ in range(3)]
    shape = rnd.random()
    if shape < 0.05:
        v[2] = list(v[rnd.randint(0, 1)])  # a repeated vertex
    elif shape < 0.10:
        t = rnd.choice([0.5, 2.0, -1.0, rnd.uniform(-2, 2)])
        v[2] = [v[0][k] + t * (v[1][k] - v[0][k]) for k in range(3)]  # collinear
    elif shape < 0.12:
        v[1] = list(v[0])
        v[2] = list(v[0])  # one point
    elif shape < 0.20:
        c = [rnd.uniform(-h, h) for _ in range(3)]
        s = rnd.choice([0.01, 0.1, 0.5])
        v = [[c[k] + rnd.uniform(-s, s) for k in range(3)] for _ in range(3)]  # tiny: Sign3 masks its signs
    elif shape < 0.28:
        z = rnd.choice([0.0, h, -h, rnd.uniform(-h, h)])
        for p in v:
            p[2] = z  # a plane with no z slope in it, or the normal along z
    elif shape < 0.34:
        x = rnd.choice([0.0, rnd.uniform(-h, h)])
        for p in v:
            p[0] = x  # normal along x: its z component is 0
    elif shape < 0.50:
        big = 4 * h
        v = [[rnd.uniform(-big, big) for _ in range(3)] for _ in range(3)]
        for p in v:  # a large triangle through the middle of the box
            p[2] = rnd.uniform(-hz / 2, hz / 2) + rnd.uniform(-0.1, 0.1) * (p[0] + p[1])
    elif shape < 0.56:
        k = rnd.randint(0, 2)
        v[k] = [hx + hy - 0 * h, 0.0, rnd.uniform(-hz, hz)] if rnd.random() < 0.5 else [hx, hy, hz]
    return [f32(c) for p in v for c in p] + [f32(hx), f32(hy), f32(hz), f32(hr), f32(dr)]


def cases(rnd, count):
    rnd = random.Random(0x7B1B0C)  # the seed of the former check, so the same 20,000 cases
    for _ in range(20000 * count):
        w = make_case(rnd)
        regions = [Region(words_be([w[9 + k]]), name=n) for k, n in enumerate(INPUTS)]
        regions += [Region(words_be([UNSET]), name=n, out=True) for n in OUTPUTS]
        yield Case([w[:9]], regions)


SPECS = [Spec("math_triBoxOverlap", ["S9"], "i", cases,
              cover=["math_triBoxOverlap", "math_triBoxFacePlane", "math_triBoxBevel2D", "math_triBoxBevel3D",
                     "math_triBoxCheckPoint", "math_triBoxCheckLine", "math_triBoxSign3", "math_triBoxPointInTri",
                     "math_storeTriPlane"],
              cover_end={"math_triBoxOverlap": ("func_150AB1A0", 18 * 4)})]
