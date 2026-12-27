"""mp3_imdctLong (conker/src/game/Audio/Mp3Decoder/mp3imdctlong.s) against port/src/asm/mp3imdctlong.c.

Each case gives the 18 values of xr (the routine writes its sums back to xr), the 18 values of the overlap, the 36
values of the window (the fifth argument, on the stack) and an odd or even subband (only bit 0 counts: edges of sb
too). Most values are of the decoder's range, some are small integers so that sums are exact, some all +0.0 or -0.0,
and some large so that products overflow. A window is often one of the game's forms: sin((i + 0.5) * pi / 36), or
zeros. The trap inputs: an edge value (NaN, denormal, infinity) in about one case of ten."""
import math

from gen import INT_EDGES, f2b, floats, words_be
from harness import Case, Region, Spec

XR, OUT, OV, WIN = 0x80600000, 0x80601000, 0x80602000, 0x80603000
SENT = 0xA5


def values(rnd, n):
    k = rnd.random()
    if k < 0.1:
        return [0] * n
    if k < 0.15:  # -0.0: the signs of zero sums and of the odd elements of an odd subband
        return [0x80000000] * n
    if k < 0.3:
        return [f2b(float(rnd.randint(-8, 8))) for _ in range(n)]
    if k < 0.4:
        return floats(rnd, n, edge=0.0, lo=-3e38, hi=3e38)
    return floats(rnd, n, edge=0.02 if rnd.random() < 0.3 else 0.0, lo=-30000.0, hi=30000.0)


def window(rnd):
    k = rnd.random()
    if k < 0.3:  # the long window of block type 0 (mp3_initTables)
        return [f2b(math.sin((i + 0.5) * math.pi / 36)) for i in range(36)]
    if k < 0.4:
        return [f2b(float(rnd.choice((0, 1, -1)))) for _ in range(36)]
    if k < 0.5:
        return values(rnd, 36)
    return floats(rnd, 36, edge=0.02 if rnd.random() < 0.3 else 0.0, lo=-1.0, hi=1.0)


def cases(rnd, count):
    for _ in range(1500 * count):
        sb = rnd.choice(INT_EDGES) if rnd.random() < 0.2 else rnd.randrange(32)
        yield Case([XR, sb, OUT, OV, WIN], [
            Region(words_be(values(rnd, 18)), addr=XR, out=True),
            Region(bytes([SENT]) * 72, addr=OUT, out=True),
            Region(words_be(values(rnd, 18)), addr=OV, out=True),
            Region(words_be(window(rnd)), addr=WIN)], note="sb %d" % sb)


SPECS = [Spec("mp3_imdctLong", ["i"] * 5, "v", cases)]
