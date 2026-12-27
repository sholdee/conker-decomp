"""conker/src/game/Math/Rand64/rand64.s against port/src/asm/rand64.c."""
from gen import INT_EDGES
from harness import Case, Region, Spec

STATE_EDGES = [0, 1, 0xFFFFFFFFFFFFFFFF, 0x8000000000000000, 0x7FFFFFFFFFFFFFFF, 0xAB8D9F7781280783,
               0x00000000FFFFFFFF, 0xFFFFFFFF00000000, 0x00000001FFFFFFFF, 0x80000000, 0xFFFFF]


def state(rnd):
    return rnd.choice(STATE_EDGES) if rnd.random() < 0.2 else rnd.getrandbits(64)


def from_state(rnd, count):
    for _ in range(500 * count):
        yield Case([], [Region(state(rnd).to_bytes(8, "big"), name="gRandomState", layout="d", out=True)])


def seed(rnd, count):
    for _ in range(300 * count):
        s = rnd.choice(INT_EDGES) if rnd.random() < 0.3 else rnd.getrandbits(32)
        yield Case([s], [Region(state(rnd).to_bytes(8, "big"), name="gRandomState", layout="d", out=True)])


def ints(n):
    def cases(rnd, count):
        for _ in range(1000 * count):
            yield Case([rnd.choice(INT_EDGES) if rnd.random() < 0.25 else
                        rnd.randint(-5000, 5000) & 0xFFFFFFFF if rnd.random() < 0.6 else rnd.getrandbits(32)
                        for _ in range(n)])
    return cases


SPECS = [
    Spec("math_random", [], "i", from_state),
    Spec("math_randomU8", [], "i", from_state, cover=[]),  # the same code as math_random: all of $v0
    Spec("math_randomFloat", [], "f", from_state),
    Spec("math_seedRandom", ["i"], "v", seed),
    Spec("math_distance3D", ["i", "i", "i"], "i", ints(3)),
    Spec("math_distance2D", ["i", "i", "i", "i"], "i", ints(4), cover=["math_distance2D", "func_150AD990"]),
]
