"""mp3_imdctShort (conker/src/game/Audio/Mp3Decoder/mp3imdctshort.s) against port/src/asm/mp3imdctshort.c.

Each case gives the 18 values of xr (the routine writes its sums back to xr), the 18 values of the overlap, and an
odd or even subband (only bit 0 counts: edges of sb too). Most values are of the decoder's range, some are small
integers so that sums are exact, some all +0.0 or -0.0, and some large so that products overflow. The trap inputs: an edge
value (NaN, denormal, infinity) in about one case of ten."""

from gen import INT_EDGES, f2b, floats, words_be
from harness import Case, Region, Spec

XR, OUT, OV = 0x80600000, 0x80601000, 0x80602000
SENT = 0xA5


def values(rnd, n):
    k = rnd.random()
    if k < 0.1:
        return [0] * n
    if k < 0.15:  # -0.0: -buf - overlap is +0.0 where -(buf + overlap) is -0.0
        return [0x80000000] * n
    if k < 0.3:
        return [f2b(float(rnd.randint(-8, 8))) for _ in range(n)]
    if k < 0.4:
        return floats(rnd, n, edge=0.0, lo=-3e38, hi=3e38)
    return floats(rnd, n, edge=0.02 if rnd.random() < 0.3 else 0.0, lo=-30000.0, hi=30000.0)


def cases(rnd, count):
    for _ in range(1500 * count):
        sb = rnd.choice(INT_EDGES) if rnd.random() < 0.2 else rnd.randrange(32)
        yield Case([XR, sb, OUT, OV], [
            Region(words_be(values(rnd, 18)), addr=XR, out=True),
            Region(bytes([SENT]) * 72, addr=OUT, out=True),
            Region(words_be(values(rnd, 18)), addr=OV, out=True)], note="sb %d" % sb)


SPECS = [Spec("mp3_imdctShort", ["i"] * 4, "v", cases)]
