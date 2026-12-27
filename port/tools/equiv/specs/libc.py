"""conker/src/libultra/libc/bzero.s and bcopy.s against port/src/platform/libc.c. One 512-byte arena at an N64 address
holds the source and the destination, so the cases include overlaps in both directions, and 16 more bytes:
the original's word reads may read past the last byte that it copies. Sizes are 0 or more: a negative size
makes the original trap on an integer overflow (bcopy's `add`) or run away, and the C return at once
(port/docs/research/hasm-equiv.md)."""
from harness import Case, Region, Spec

ARENA = 0x80100000
SIZE = 512


def size(rnd):
    k = rnd.random()
    if k < 0.15:
        return rnd.choice([0, 1, 2, 3, 4, 7, 8, 15, 16, 17, 31, 32, 33, 64])
    if k < 0.7:
        return rnd.randint(0, 40)
    return rnd.randint(0, 200)


def arena(rnd):
    return Region(bytes(rnd.getrandbits(8) for _ in range(SIZE + 16)), addr=ARENA, layout="b", out=True)


def zero(rnd, count):
    for _ in range(600 * count):
        n = size(rnd)
        dst = ARENA + rnd.randint(0, 40)
        if dst + n > ARENA + SIZE:
            n = ARENA + SIZE - dst
        yield Case([dst, n], [arena(rnd)])


def copy(rnd, count):
    for _ in range(1000 * count):
        n = size(rnd)
        src = ARENA + 64 + rnd.randint(0, 80)
        k = rnd.random()
        if k < 0.3:
            dst = src + rnd.randint(-12, 12)  # a close overlap, either way
        elif k < 0.5:
            dst = src + rnd.choice([-1, 1]) * rnd.randint(0, 64) // 4 * 4  # aligned to each other
        else:
            dst = ARENA + rnd.randint(0, SIZE // 2)
        n = min(n, ARENA + SIZE - max(src, dst))
        yield Case([src, dst, n], [arena(rnd)])


# The assembler moved the first instruction of each of these targets into the delay slot of the likely branch or
# the `b` before it, and no branch reaches the original any more.
UNREACHABLE = [0x30, 0xA4, 0x194, 0x214]
SPECS = [Spec("bzero", ["i", "i"], "v", zero),
         Spec("bcopy", ["i", "i", "i"], "v", copy, unreachable={"bcopy": UNREACHABLE})]
