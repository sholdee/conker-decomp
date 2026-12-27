"""The exact corners of the RT64 companion (conkerCorners in src/gbi/rt64_gbi_rdp.cpp, from
port/rt64/patches/02-triangles-and-depth.patch). No ROM,
no GPU and no game.

RT64 gets RDP triangle words and rebuilds three corners from the edges. It puts the bottom corner on the H edge with
the rounded slope DxHDy, so the corner can miss by a fraction of a pixel the corner that a neighbour triangle holds
exactly. At 5x and higher the gap shows as thin lines where triangles meet. The 1x frame comparison
(port/tools/rt64compare.py) cannot see it. The patch gets the exact corners back: it inverts the slope rounding of the
port's triangle setup (port/src/picture/geometry.c, slope() and edgeStart()). Where the words do not fit that setup, RT64 keeps
its own rebuild.

The Python functions below copy geometry.c, RT64's rebuild and conkerCorners line by line. Change them with the source.
The copy of the setup is checked against the reference words of tests/test_edge_slope.c."""
import hashlib
import math
from pathlib import Path
import random
import re
import struct
import unittest

INT32_MAX = (1 << 31) - 1


def s32(v):
    v &= 0xffffffff
    return v - (1 << 32) if v & 0x80000000 else v


def s16(v):
    v &= 0xffff
    return v - (1 << 16) if v & 0x8000 else v


def sat32(a):
    return max(-(1 << 31), min(INT32_MAX, a))


def sat16(a):
    return max(-32768, min(32767, a))


def tdiv(a, b):
    """C integer division, which truncates toward zero."""
    q = abs(a) // abs(b)
    return q if (a < 0) == (b < 0) else -q


# geometry.c: mul(), reciprocal(), slope() and edgeStart().
def mul(a, b):
    full = (a * b) >> 16
    partial = full - (a >> 16) * (b >> 16) * 65536
    return s32((sat32(full) & 0xffff0000) | (sat32(partial) & 0xffff))


def reciprocal(value):
    if value == 0:
        return INT32_MAX
    if value == -32768:
        return -65536
    sign = 0xffffffff if value < 0 else 0
    mag = (value & 0xffffffff) ^ sign
    if -32768 < value < 0:
        mag = (mag + 1) & 0xffffffff
    shift = 32 - mag.bit_length()
    index = ((mag << shift) & 0xffffffff) >> 22 & 511
    mantissa = ((((1 << 34) // (512 + index)) + 1) >> 8) if index else 131071
    return s32((((mantissa << 14) & 0xffffffff) >> (31 - shift)) ^ sign)


def slope(dx, dy):
    result = mul(dx * 4096, mul(reciprocal(dy), 32))
    integer = result >> 16
    if integer < -257:
        integer = sat16(2 * integer + 257)
    if integer > 256:
        integer = 256
    return s32(integer * 65536 + (result & 0xffff))


def edge_start(x, y, dxdy):
    return s32(x * 16384 - tdiv(dxdy & ~7, 4) * (y & 3))


def setup(a, b, c):
    """The first 8 words of geometry.c's setup() for screen corners (x, y) in quarter pixels, or None if the
    triangle has no area. The vertex order follows setup()."""
    p = [a, b, c]
    cross = (sat16(p[1][0] - p[0][0]) * sat16(p[2][1] - p[0][1]) -
             sat16(p[2][0] - p[0][0]) * sat16(p[1][1] - p[0][1]))
    if sat32(cross) == 0:
        return None
    lo = 0 if p[0][1] < p[1][1] else 1
    hi = 1 if lo == 0 else 0
    v0 = 2 if p[lo][1] >= p[2][1] else lo
    lo = lo if v0 == 2 else 2
    v1 = lo if p[lo][1] < p[hi][1] else hi
    v2 = hi if v1 == lo else lo
    v0, v1, v2 = p[v0], p[v1], p[v2]
    dxm, dym = sat16(v1[0] - v0[0]), sat16(v1[1] - v0[1])
    dxb, dyb = sat16(v2[0] - v0[0]), sat16(v2[1] - v0[1])
    area = sat32(dym * dxb - dyb * dxm)
    major, upper = slope(dxb, dyb), slope(dxm, dym)
    return [(0xc8 << 24) | ((area < 0) << 23) | (v2[1] & 0xffff),
            ((v1[1] & 0xffff) << 16) | (v0[1] & 0xffff),
            (v1[0] * 16384) & 0xffffffff,
            slope(sat16(v2[0] - v1[0]), sat16(v2[1] - v1[1])) & 0xffffffff,
            edge_start(v0[0], v0[1], major) & 0xffffffff, major & 0xffffffff,
            edge_start(v0[0], v0[1], upper) & 0xffffffff, upper & 0xffffffff], (v0, v1, v2)


def fields(words):
    """The values that rt64_gbi_rdp.cpp's decodeTriangles reads: yh, ym, yl, xl, DxLDy, xh, DxHDy."""
    return (s16(words[1]), s16(words[1] >> 16), s16(words[0]), s32(words[2]), s32(words[3]), s32(words[4]),
            s32(words[5]))


def f32(x):
    return struct.unpack('f', struct.pack('f', x))[0]


def rt64_bottom(words):
    """RT64's bottom corner x in pixels (rt64_gbi_rdp.cpp, x2 = dxhdy * yl + hIntercept), in float32."""
    yh, _, yl, _, _, xh, dxh = fields(words)
    dxhdy = f32(dxh / 65536)
    h_intercept = f32(f32(xh / 65536) - f32(dxhdy * math.floor(yh / 4)))
    return f32(f32(dxhdy * (yl / 4)) + h_intercept)


def conker_corners(yh, ym, yl, xl, dxl, xh, dxh):
    """conkerCorners: the exact top and bottom x in quarter pixels, or None where the words do not fit the setup."""
    top = xh + tdiv(dxh & ~7, 4) * (yh & 3)
    if top % 16384 or xl % 16384:
        return None
    x0, x1, dy = top // 16384, xl // 16384, yl - yh
    if dy <= 0:
        return None
    exact = dxh * dy / 65536.0
    estimate = int(math.copysign(math.floor(abs(exact) + 0.5), exact))  # llround
    span = abs(estimate) * dy // (1 << 18) + 4
    for step in range(span + 1):
        for dx in (estimate - step, estimate + step):
            if dx < -32768 or dx > 32767 or slope(dx, dy) != dxh:
                continue
            if yl > ym and slope(max(-32768, min(32767, x0 + dx - x1)), yl - ym) != dxl:
                continue
            return x0, x0 + dx
    return None


def triangles(count, seed=1):
    """Random triangles in quarter pixels, 8 to 1,280 pixels across, some with a flat top or a flat bottom."""
    rng = random.Random(seed)
    out = []
    while len(out) < count:
        size = rng.choice([8, 32, 100, 320, 640, 1280]) * 4
        cx, cy = rng.randint(-400, 1600), rng.randint(-400, 1200)
        p = [(cx + rng.randint(-size, size) // 2, cy + rng.randint(-size, size) // 2) for _ in range(3)]
        if rng.random() < 0.1:
            p[1] = (p[1][0], p[rng.randint(0, 1) * 2][1])
        made = setup(*p)
        if made:
            out.append(made)
    return out


class SetupCopyTest(unittest.TestCase):
    def test_corner_patch_pin(self):
        patch = (Path(__file__).resolve().parents[1] / "rt64" / "patches" /
                 "02-triangles-and-depth.patch").read_bytes()
        # Include the patch's leading '+' on each line and the newline after the closing brace.
        block = re.search(rb"^\+        static int32_t conkerSat32\(.*?"
                          rb"^\+        static bool conkerCorners\(.*?^\+        }\n", patch, re.M | re.S)
        message = "Update the Python copy with the C++ in the patch and renew the SHA-256 pin."
        self.assertIsNotNone(block, message)
        self.assertEqual(hashlib.sha256(block.group()).hexdigest(),
                         "413f0a0f3f95101c386e8ea656444a89cc36aa56b072a20e550729b77fd12760", message)

    def test_setup_copy_gives_the_reference_words(self):
        source = (Path(__file__).resolve().parent / "test_edge_slope.c").read_text()
        cases = re.findall(r"\{\{\{(-?\d+), (-?\d+)\}, \{(-?\d+), (-?\d+)\}, \{(-?\d+), (-?\d+)\}\},\s*"
                           r"\{((?:0x[0-9a-f]{8}, ){7}0x[0-9a-f]{8})\}\}", source)
        self.assertGreaterEqual(len(cases), 8)
        for case in cases:
            xy = [int(v) for v in case[:6]]
            expected = [int(v, 16) for v in case[6].split(", ")]
            words, _ = setup((xy[0], xy[1]), (xy[2], xy[3]), (xy[4], xy[5]))
            words[0] &= 0x0080ffff
            self.assertEqual([f"{w:08x}" for w in words], [f"{w:08x}" for w in expected], xy)


class CornerTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cases = triangles(3000)

    def test_exact_corners_round_trip(self):
        misses = []
        for words, (v0, _, v2) in self.cases:
            if conker_corners(*fields(words)) != (v0[0], v2[0]):
                misses.append((v0, v2, conker_corners(*fields(words))))
        self.assertEqual(misses, [])

    def test_rt64_bottom_corner_misses(self):
        # The cause of the seams: without the patch, the bottom corner is off by up to a few tenths of a pixel.
        errors = sorted(abs(rt64_bottom(words) - v2[0] / 4) for words, (_, _, v2) in self.cases)
        self.assertGreater(errors[-1], 0.1)
        self.assertGreater(sum(e > 0.02 for e in errors), 10)

    def test_words_from_elsewhere_keep_rt64s_rebuild(self):
        words, _ = setup((400, 100), (-1600, 101), (420, 300))
        yh, ym, yl, xl, dxl, xh, dxh = fields(words)
        self.assertIsNotNone(conker_corners(yh, ym, yl, xl, dxl, xh, dxh))
        self.assertIsNone(conker_corners(yh, ym, yl, xl, dxl, xh + 1, dxh))   # top not on the quarter-pixel grid
        self.assertIsNone(conker_corners(yh, ym, yl, xl + 1, dxl, xh, dxh))   # middle corner not on the grid
        self.assertIsNone(conker_corners(yh, ym, yl, xl, dxl, xh, dxh + 1))   # no dx gives this H slope
        self.assertIsNone(conker_corners(yh, ym, yl, xl, dxl + 1, xh, dxh))   # the L slope does not match
        self.assertIsNone(conker_corners(yh, ym, yh, xl, dxl, xh, dxh))       # no height


if __name__ == "__main__":
    unittest.main()
