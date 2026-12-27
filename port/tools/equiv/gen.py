"""Helpers of the case generators of the specs (port/tools/equiv/specs)."""
import struct

from fpu import f2b, b2f  # noqa: F401  (re-exported for the specs)

MIN_NORMAL, MAX_NORMAL = 0x00800000, 0x7F7FFFFF
MIN_DENORMAL, MAX_DENORMAL = 0x00000001, 0x007FFFFF
QNAN, SNAN = 0x7FBFFFFF, 0x7FC00000  # MIPS: the top fraction bit set means signaling
INF = 0x7F800000
FLOAT_EDGES = [0, 0x80000000, MIN_DENORMAL, MAX_DENORMAL, 0x80000001, MIN_NORMAL, 0x80800000, MAX_NORMAL,
               0xFF7FFFFF, INF, 0xFF800000, QNAN, SNAN, f2b(1.0), f2b(-1.0), f2b(0.5), f2b(65536.0),
               f2b(2.0 ** 24), f2b(2.0 ** 24 + 2), f2b(2.0 ** 31), f2b(-2.0 ** 31), f2b(1.5), f2b(2.5), f2b(-2.5),
               0x00800001, 0x00FFFFFF, 0x3F7FFFFF, 0x3F800001]
INT_EDGES = [0, 1, 0xFFFFFFFF, 0x7FFF, 0x8000, 0xFFFF, 0xFFFF8000, 0x7FFFFFFF, 0x80000000, 0x80000001, 2, 3]


def ordinary(rnd, lo=-1000.0, hi=1000.0):
    """A float in [lo, hi): uniform, an integer, or a small binary fraction (exact ties)."""
    k = rnd.random()
    if k < 0.2:
        return f2b(float(rnd.randint(int(lo), int(hi))))
    if k < 0.3:
        return f2b(rnd.randint(-64, 64) / 8.0)
    return f2b(rnd.uniform(lo, hi))


def floats(rnd, n, edge=0.1, lo=-1000.0, hi=1000.0):
    """n float bits, most ordinary, each an edge value with probability edge."""
    return [rnd.choice(FLOAT_EDGES) if rnd.random() < edge else ordinary(rnd, lo, hi) for _ in range(n)]


def words_be(ws):
    return b"".join((w & 0xFFFFFFFF).to_bytes(4, "big") for w in ws)


def be_words(data):
    return [int.from_bytes(data[i:i + 4], "big") for i in range(0, len(data), 4)]


def f32(x):
    return f2b(x)


def pack_double(x):
    return struct.unpack(">Q", struct.pack(">d", x))[0]
