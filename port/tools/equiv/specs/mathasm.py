"""The maths routines of port/src/platform/mathasm.c against their .s files: libultra's guMtxIdentF, guMtxF2L and sqrtf,
and the game's matrix, vector and sine routines. Each case has one arena of float words at an N64 address; the
pointer arguments point into it, so out may equal an input (math_mtxMulF allows that)."""
import callees
from fpu import f2b
from gen import FLOAT_EDGES, f32, floats, ordinary, words_be
from harness import Case, Region, Spec
from specs.rayworld import TRAP_FLOATS

ARENA = 0x80200000
WORDS = 64  # four matrices


def arena(rnd, edge=0.05, lo=-1000.0, hi=1000.0):
    return Region(words_be(floats(rnd, WORDS, edge, lo, hi)), addr=ARENA, out=True)


def ptr(k):
    return ARENA + 64 * k


def scalar(rnd, edge=0.1, lo=-1000.0, hi=1000.0):
    return rnd.choice(FLOAT_EDGES) if rnd.random() < edge else ordinary(rnd, lo, hi)


def mtx_only(rnd, count):  # guMtxIdentF, math_mtxIdentity
    for _ in range(20 * count):
        yield Case([ptr(rnd.randint(0, 3))], [arena(rnd)])


def f2l(rnd, count):
    for i in range(1000 * count):
        lo = rnd.choice([-1.0, -100.0, -32768.0, -40000.0])  # past 32768 the product leaves the 32-bit range
        a = Region(words_be(floats(rnd, WORDS, 0.02, lo, -lo)), addr=ARENA, out=True)
        yield Case([ptr(0), ptr(rnd.randint(1, 3))], [a])



def ftol(rnd, count):  # math_mtxFToLInPlace: 1 to 4 matrices from any of the four, in place
    for i in range(1000 * count):
        lo = rnd.choice([-1.0, -100.0, -32768.0, -40000.0])  # past 32768 the product leaves the 32-bit range
        a = Region(words_be(floats(rnd, WORDS, 0.02, lo, -lo)), addr=ARENA, out=True)
        k = rnd.randrange(4)
        yield Case([ptr(k), rnd.randint(1, 4 - k)], [a])

def rotate_rpy(rnd, count):
    """Angles of every size, and results of cosf and sinf: random in [-1, 1], exact 0 and +-1, and sometimes a
    trap float."""
    for _ in range(1500 * count):
        angles = [f2b(rnd.choice([0.0, 90.0, -180.0, rnd.uniform(-360, 360), rnd.uniform(-1e6, 1e6)]))
                  for _ in range(3)]
        results = [f2b(rnd.choice([0.0, 1.0, -1.0, rnd.uniform(-1, 1), rnd.uniform(-1, 1)])) for _ in range(6)]
        if rnd.random() < 0.03:
            angles[rnd.randrange(3)] = rnd.choice(TRAP_FLOATS)
        if rnd.random() < 0.03:
            results[rnd.randrange(6)] = rnd.choice(TRAP_FLOATS)
        yield Case([ptr(rnd.randint(0, 3))] + angles, [arena(rnd)] + callees.regions(results, 6))


def rotate_rpyf(rnd, count):
    """Angles of every size; math_cos and math_sin are the original routines here and the C versions there."""
    for _ in range(1500 * count):
        angles = [f2b(rnd.choice([0.0, 90.0, -180.0, 45.0, rnd.uniform(-360, 360), rnd.uniform(-1e5, 1e5)]))
                  for _ in range(3)]
        if rnd.random() < 0.03:
            angles[rnd.randrange(3)] = rnd.choice(TRAP_FLOATS)
        yield Case([ptr(rnd.randint(0, 3))] + angles, [arena(rnd)])


def fixed_xyz(rnd):
    """One coordinate for a fixed-point matrix (times 65536, truncated): values of every size, the edges of the 32-bit
    range of the product (+-32768 and its neighbours), exact and nearly exact multiples of 1/65536 of both signs (where
    truncation and rounding differ), and sometimes a trap float."""
    k = rnd.random()
    if k < 0.02:
        return rnd.choice(TRAP_FLOATS)
    if k < 0.06:
        return rnd.choice(FLOAT_EDGES)
    if k < 0.14:
        return (f2b(rnd.choice([32768.0, -32768.0, 32767.0, -32767.0, 16384.0])) + rnd.randint(-2, 2)) & 0xFFFFFFFF
    if k < 0.5:
        b = f2b(rnd.randint(-2 ** 21, 2 ** 21) / 65536.0 + rnd.choice([0.0, 0.5, -0.5, 0.25]) / 65536.0)
        return (b + rnd.choice([0, 0, 1, -1])) & 0xFFFFFFFF
    return ordinary(rnd, *rnd.choice([(-1.0, 1.0), (-1000.0, 1000.0), (-33000.0, 33000.0)]))


def translate(rnd, count):  # math_mtxTranslate
    for _ in range(1500 * count):
        yield Case([ptr(rnd.randint(0, 3)), fixed_xyz(rnd), fixed_xyz(rnd), fixed_xyz(rnd)], [arena(rnd)])


def rot_scale(rnd, count):  # math_mtxRotScaleF: math_cos and math_sin as in rotate_rpyf, and three scales
    for _ in range(1500 * count):
        angles = [f2b(rnd.choice([0.0, 90.0, -180.0, 45.0, rnd.uniform(-360, 360), rnd.uniform(-1e5, 1e5)]))
                  for _ in range(3)]
        scales = [rnd.choice([f2b(1.0), f2b(-1.0), scalar(rnd, 0.05, -10.0, 10.0), scalar(rnd, 0.05)]) for _ in range(3)]
        if rnd.random() < 0.03:
            angles[rnd.randrange(3)] = rnd.choice(TRAP_FLOATS)
        if rnd.random() < 0.03:
            scales[rnd.randrange(3)] = rnd.choice(TRAP_FLOATS)
        yield Case([ptr(rnd.randint(0, 3))] + angles + scales, [arena(rnd)])


def mtx_xyz(rnd, count):  # math_mtxTranslateF, math_mtxScaleF
    for _ in range(300 * count):
        yield Case([ptr(rnd.randint(0, 3)), scalar(rnd), scalar(rnd), scalar(rnd)], [arena(rnd)])


def mul(rnd, count):
    for _ in range(2000 * count):
        a, b = rnd.randint(0, 3), rnd.randint(0, 3)
        out = rnd.choice([a, b, rnd.randint(0, 3)])
        yield Case([ptr(a), ptr(b), ptr(out)], [arena(rnd, 0.01)])


def transform(n_out):
    def cases(rnd, count):
        for _ in range(1500 * count):
            outs = [ARENA + 64 * 3 + 4 * k for k in range(n_out)]
            if rnd.random() < 0.2:
                rnd.shuffle(outs)
            yield Case([ptr(0), scalar(rnd, 0.03), scalar(rnd, 0.03), scalar(rnd, 0.03)] + outs, [arena(rnd, 0.01)])
    return cases


def vec2(rnd, count):  # math_dot3, math_cross3 (with an out pointer)
    for _ in range(1500 * count):
        yield Case([ptr(0) + 4 * rnd.randint(0, 12), ptr(1) + 4 * rnd.randint(0, 12), ptr(2) + 4 * rnd.randint(0, 12)],
                   [arena(rnd, 0.03)])


def vec1(rnd, count):  # math_length3
    for _ in range(1500 * count):
        yield Case([ptr(0) + 4 * rnd.randint(0, 12)], [arena(rnd, 0.03, -1e6, 1e6)])


def angle(rnd, count):
    for _ in range(3000 * count):
        k = rnd.random()
        if k < 0.1:
            x = rnd.choice(FLOAT_EDGES)
        elif k < 0.3:
            x = f32(rnd.uniform(-1.6, 1.6))  # the polynomial alone
        elif k < 0.4:
            x = f32(rnd.choice([1.5, -1.5, 2.0 ** 28, -2.0 ** 28, 0.0009, 0.00097, 3.1415927, 1.5707964]))
            x += rnd.randint(-2, 2)
        else:
            x = f32(rnd.uniform(-1e5, 1e5) if rnd.random() < 0.8 else rnd.uniform(-3e8, 3e8))
        yield Case([x & 0xFFFFFFFF])


def sqrt_cases(rnd, count):
    for _ in range(2000 * count):
        yield Case([scalar(rnd, 0.2, 0.0, 1e9) if rnd.random() < 0.9 else scalar(rnd, 0.5)])


SPECS = [
    Spec("guMtxIdentF", ["i"], "v", mtx_only),
    Spec("guMtxF2L", ["i", "i"], "v", f2l),
    Spec("math_mtxFToLInPlace", ["i", "i"], "v", ftol),
    Spec("math_mtxIdentity", ["i"], "v", mtx_only),
    Spec("math_mtxRotateRPY", ["i", "f", "f", "f"], "v", rotate_rpy, callees=["cosf", "sinf"]),
    Spec("math_mtxRotateRPYF", ["i", "f", "f", "f"], "v", rotate_rpyf),
    Spec("math_mtxTranslate", ["i", "f", "f", "f"], "v", translate),
    Spec("math_mtxRotScaleF", ["i", "f", "f", "f", "f", "f", "f"], "v", rot_scale),
    Spec("math_mtxTranslateF", ["i", "f", "f", "f"], "v", mtx_xyz),
    Spec("math_mtxScaleF", ["i", "f", "f", "f"], "v", mtx_xyz),
    Spec("math_mtxMulF", ["i", "i", "i"], "v", mul),
    Spec("math_transformPoint", ["i", "f", "f", "f", "i", "i", "i"], "v", transform(3)),
    Spec("math_transformPointW", ["i", "f", "f", "f", "i", "i", "i", "i"], "v", transform(4),
         cover=["math_transformPointW", "math_storeTransformW"]),
    Spec("math_dot3", ["i", "i"], "f", vec2),
    Spec("math_length3", ["i"], "f", vec1),
    Spec("math_cross3", ["i", "i", "i"], "v", vec2),
    Spec("math_sin", ["f"], "f", angle, cover=["math_sin", "math_sinReturn"]),
    Spec("math_cos", ["f"], "f", angle),
    Spec("sqrtf", ["f"], "f", sqrt_cases),
]
