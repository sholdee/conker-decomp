"""effect_drawStarField (conker/src/game/Effects/StarField/starfield.s) against port/src/asm/starfield.c.

The routine always walks the 8000 stars of gSkyData. Each case gives the stars, a view matrix and the current view
(gViews, gCurrentView), and compares the display list and the returned pointer. The original writes the stars'
commands through the uncached alias (gfx | 0x20000000) and a first G_NOOP through gfx itself. The runner maps the
alias onto the same RAM.

Most cases are a star field as env_initStars makes it (game/Env/Sky/sky.c) and a matrix of a camera: about one star
in ten is in front (depth above 203). The exact cases use a matrix of 0 and 1 and a scale of 128, so that the
screen point, its fractions and the four weights are exact binary fractions: they meet the bounds of the view
exactly, and they give rounding ties in cvt.w.s. The big cases put the points near x = 2^18, where the low word of
the G_FILLRECT command has bit 31 set (the original sign-extends it) and the 64-bit add of one pixel carries into the
high word. The trap inputs: NaN and infinite halves of a star, a NaN or infinite matrix or view field, and a point out
of the 32-bit range (trunc.w.s traps).

The view's width and height are only compared (c.ult.s), never used in arithmetic. So a NaN or a denormal there
reaches the compare with no trap before it. The field cases put one star on screen, below 0 or exactly at 0, with a
NaN or a denormal width or height:
- a MIPS quiet NaN (an x86 signaling NaN): c.ult.s does not trap, and the host compare raises invalid (`trap`)
- a MIPS signaling NaN with the point below 0: the original runs the second c.ult.s in the delay slot of the first
  branch and traps (V)
- a denormal with the point exactly at 0: with --flush, the N64 draws the star and the host's DAZ reads the bound
  as 0 and skips it (`value`). By default both draw it."""
import math

from fpu import b2f, f2b
from gen import FLOAT_EDGES, MAX_DENORMAL, MIN_DENORMAL, words_be
from harness import Case, Region, Spec

SKY, MTX, VIEWS, DL = 0x80500000, 0x80520000, 0x80530000, 0x80600000
STARS = 8000
STARS_PER_REGION = 160  # the runner's layout text holds at most 1023 characters: "h3,b2," per star
# The runner reads a case as one line of at most 1 MiB. The stars and their layouts take about 180 KB of it, so a case
# gives room for at most this many stars in front.
MAX_DRAWN = 5000
VIEW_SIZE = 0x180
TRAP_HALVES = [0x7F80, 0xFF80, 0x7FC0, 0x7FBF, 0xFFC0, 0x0001, 0x8001, 0x7F7F]
SKIP = 203.0


def half(f):
    """The high half of a float: the routine reads each coordinate as a float with its low 16 bits zero."""
    return f2b(f) >> 16


def value(h):
    return b2f((h & 0xFFFF) << 16)


def init_star(rnd):
    """A star as env_initStars makes it: a point of a sphere of radius 256, in integer coordinates."""
    longitude = rnd.randrange(36000) * 0.0001745329209
    v = (rnd.randrange(1584400) - 792100) * 0.01
    latitude = (89.0 - math.sqrt(v) if v >= 0 else math.sqrt(-v) - 89.0) * 0.01745329238
    height = int(math.sin(latitude) * 256.0)
    ring = math.sqrt(0x10000 - height * height)
    x, z = int(math.sin(longitude) * ring), int(math.cos(longitude) * ring)
    return [half(float(x)), half(float(height)), half(float(z)), rnd.randrange(5), rnd.randrange(64, 255)]


def star_regions(stars, tail):
    """The stars in N64 order, in regions of STARS_PER_REGION stars. After the last star, the original loads two
    halfwords of the next one, which it does not use: `tail` gives those 4 bytes."""
    data = b"".join((x & 0xFFFF).to_bytes(2, "big") + (y & 0xFFFF).to_bytes(2, "big") + (z & 0xFFFF).to_bytes(2, "big")
                    + bytes([c & 0xFF, b & 0xFF]) for x, y, z, c, b in stars)
    regions = []
    for i in range(0, STARS, STARS_PER_REGION):
        n = min(STARS_PER_REGION, STARS - i)
        regions.append(Region(data[8 * i:8 * (i + n)], addr=SKY + 8 * i, layout=[("h", 3), ("b", 2)] * n))
    regions.append(Region(tail, addr=SKY + 8 * STARS, layout="b"))
    return regions


def drawn_bound(stars, mtx):
    """At least the number of stars that the routine draws: each star whose depth is above 203, with a margin for
    single-precision rounding, and each star with a value that is not finite."""
    count = 0
    col = [b2f(mtx[4 * r + 3]) for r in range(3)]
    for x, y, z, _, _ in stars:
        terms = [c * value(h) for c, h in zip(col, (x, y, z))]
        if not all(math.isfinite(t) for t in terms):
            count += 1
            continue
        mag = sum(abs(t) for t in terms)
        if mag > 1e37 or sum(terms) > SKIP - 1e-5 * mag - 1e-3:
            count += 1
    return count


def make_case(rnd, stars, mtx, view, current, note, aligned=None):
    """mtx: 16 float bits, row by row. view: the fields (width, height, halfWidth, halfHeight, top, left)."""
    views = bytearray(rnd.randbytes(4 * VIEW_SIZE))
    base = current * VIEW_SIZE
    for offset, bits in zip((0x4, 0x8, 0xC, 0x10, 0x24, 0x2C), view):
        views[base + offset:base + offset + 4] = words_be([bits])
    gfx = DL + (rnd.choice([0, 8]) if aligned is None else (0 if aligned else 8))
    drawn = drawn_bound(stars, mtx)
    assert drawn <= MAX_DRAWN, "%s: up to %d stars drawn, more than the runner's line holds" % (note, drawn)
    size = 64 * drawn
    regions = star_regions(stars, rnd.randbytes(4))
    regions += [Region(words_be([SKY]), name="gSkyData"), Region(words_be(mtx), addr=MTX),
                Region(views, addr=VIEWS), Region(words_be([VIEWS]), name="gViews"),
                Region(words_be([current]), name="gCurrentView")]
    if gfx & 8:
        # The G_NOOP goes through gfx itself, before the routine sets the alias bit.
        regions.append(Region(rnd.randbytes(8), addr=gfx, out=True))
        gfx_stars = gfx + 8
    else:
        gfx_stars = gfx
    if size:
        regions.append(Region(rnd.randbytes(size), addr=gfx_stars | 0x20000000, out=True))
    return Case([gfx, MTX], regions, note=note)


def camera(rnd):
    """A view-projection matrix as a camera gives it: column 0 and 1 the right and up axes times a cotangent, and
    column 3 the forward axis (the depth)."""
    a, b, c = (rnd.uniform(-math.pi, math.pi) for _ in range(3))
    ca, sa, cb, sb, cc, sc = math.cos(a), math.sin(a), math.cos(b), math.sin(b), math.cos(c), math.sin(c)
    rot = [[cb * cc, sa * sb * cc - ca * sc, ca * sb * cc + sa * sc],
           [cb * sc, sa * sb * sc + ca * cc, ca * sb * sc - sa * cc],
           [-sb, sa * cb, ca * cb]]
    kx = rnd.uniform(0.8, 2.5)
    ky = kx * rnd.choice([1.0, 4 / 3, rnd.uniform(0.5, 2)])
    m = [[0.0] * 4 for _ in range(4)]
    for i in range(3):
        m[i][0], m[i][1], m[i][3] = kx * rot[0][i], ky * rot[1][i], rot[2][i]
        m[i][2] = rnd.uniform(-1, 1)
    m[3] = [rnd.uniform(-100, 100) for _ in range(4)]
    return [f2b(v) for row in m for v in row]


def screen(rnd):
    w, h = rnd.choice([(320.0, 240.0), (160.0, 240.0), (320.0, 120.0), (160.0, 120.0), (640.0, 480.0)])
    left, top = rnd.choice([0.0, w / 2, w]), rnd.choice([0.0, h / 2, h])
    if rnd.random() < 0.3:
        left, top = rnd.uniform(-50, 50), rnd.uniform(-50, 50)
    return [f2b(v) for v in (w, h, w / 2, h / 2, top, left)]


def random_case(rnd):
    stars = [init_star(rnd) for _ in range(STARS)]
    mtx, view = camera(rnd), screen(rnd)
    current = rnd.randrange(4)
    if rnd.random() < 0.3:  # colour indices that env_initStars does not make
        for s in rnd.sample(stars, 200):
            s[3] = rnd.randrange(256)
    if rnd.random() < 0.15:  # a trap value in one input
        bad = rnd.choice(FLOAT_EDGES)
        what = rnd.randrange(3)
        if what == 0:
            # In the depth column, a value that puts more stars in front than a case holds takes another element.
            i = rnd.randrange(16)
            old, mtx[i] = mtx[i], bad
            if drawn_bound(stars, mtx) > MAX_DRAWN:
                mtx[i], mtx[rnd.choice([0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14, 15])] = old, bad
        elif what == 1:
            view[rnd.randrange(6)] = bad
        else:
            stars[rnd.randrange(STARS)][rnd.randrange(3)] = rnd.choice(TRAP_HALVES)
    return make_case(rnd, stars, mtx, view, current, "camera view %d" % current)


EXACT_MTX = [f2b(v) for v in (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0)]  # x, y, depth = z
EXACT_VIEW = (320.0, 240.0, 128.0, 128.0, -8.0, 32.0)
AT_ZERO = [(0, (-320.0, 7.25)), (1, (3.5, 240.0))]  # sx = 0 for width, sy = 0 for height
DENORMALS = (MIN_DENORMAL, MAX_DENORMAL)


def exact_star(rnd, x, y, z):
    return [half(x), half(y), half(z), rnd.randrange(6), rnd.randrange(256)]


def exact_case(rnd, extra, view, note, aligned=None):
    """Stars at depth 256 with x and y in eighths, then `extra`; the matrix passes x, y and z through. With a scale
    of 128, the screen point is (left + 128 + x / 2, top + 128 - y / 2)."""
    stars = [exact_star(rnd, rnd.randint(-2600, 2600) / 8, rnd.randint(-2000, 2000) / 8,
                        rnd.choice([256.0, 512.0, 203.0, 204.0, -256.0, -256.0, -256.0, 0.0]))
             for _ in range(STARS - len(extra))]
    stars += extra
    rnd.shuffle(stars)
    return make_case(rnd, stars, EXACT_MTX, [f2b(v) for v in view], rnd.randrange(4), note, aligned)


def bound_case(rnd, point, bits):
    """One star in front. Only the comparison uses the chosen view field (0 width, 1 height)."""
    field, (x, y) = point
    stars = [exact_star(rnd, 0, 0, -256.0) for _ in range(STARS - 1)] + [exact_star(rnd, x, y, 256.0)]
    fields = [f2b(v) for v in EXACT_VIEW]
    fields[field] = bits
    return make_case(rnd, stars, EXACT_MTX, fields, rnd.randrange(4),
                     "view field %d %08x, star (%g, %g)" % (field, bits, x, y))


def denormal_cases(rnd, count):
    # Only at zero can DAZ change the comparison with a positive denormal bound in these cases.
    for point in AT_ZERO:
        for bits in DENORMALS:
            yield bound_case(rnd, point, bits)


def cases(rnd, count):
    # A 320 x 240 view: centre (160, 120). x = -320 and 320 give sx = 0 and 320, y = 240 and -240 give sy = 0 and 240.
    view = EXACT_VIEW
    edges = [exact_star(rnd, x, y, 256.0) for x, y in [(-320, 0), (-319.875, 0), (319.875, 0), (320, 0), (0, 240),
                                                       (0, 239.875), (0, -239.875), (0, -240), (0, 0), (-321, 0),
                                                       (0, 241)]]
    edges += [exact_star(rnd, 0, 0, z) for z in (203.0, 203.5, 204.0, -1.0, 0.0)]
    yield exact_case(rnd, edges, view, "exact: the bounds of the view and of the depth", aligned=True)
    yield exact_case(rnd, edges, view, "exact: the bounds, after a G_NOOP", aligned=False)
    for c in range(6):  # every colour index, and the ties of the four weights
        ties = [[half(x / 8), half(y / 8), half(256.0), c, b] for x in range(0, 16) for y in range(0, 16)
                for b in (1, 2, 3, 5, 6, 254, 255)]
        yield exact_case(rnd, ties, view, "exact: colour %d, every eighth" % c)
    # Points near x = 2^18: the low word of the rectangle is negative, and one pixel right carries into the high word.
    for left in (262015.5, 262014.875, 262013.0, 131071.5 - 128):
        big = (1.0e6, 1.0e6, 128.0, 128.0, 0.0, left)
        extra = [exact_star(rnd, x / 8, y / 8, 256.0) for x in range(-16, 16) for y in range(-16, 16)]
        yield exact_case(rnd, extra, big, "big: left %g" % left)
    # Out of the 32-bit range: trunc.w.s traps.
    yield exact_case(rnd, [exact_star(rnd, 0, 0, 256.0)], (1.0e10, 1.0e10, 128.0, 128.0, 0.0, 3.0e9),
                     "trunc.w.s out of range")
    # A trap half in a star in front, and an infinite scale.
    for bad in TRAP_HALVES:
        yield exact_case(rnd, [[bad, half(1.0), half(256.0), 0, 9]], view, "star x %04x" % bad)
    yield exact_case(rnd, [], (320.0, 240.0, math.inf, 128.0, 0.0, 0.0), "infinite halfWidth")
    nans = (0x7FBFFFFF, 0xFFBFFFFF, 0x7FC00000, 0xFFC00000)
    off_zero = [(0, (3.5, 7.25)), (1, (3.5, 7.25)), (0, (-330.0, 7.25)), (1, (3.5, 250.0))]
    for point in off_zero + AT_ZERO:
        for bits in nans + DENORMALS:
            # Generate before filtering so the later camera cases keep the original random sequence.
            case = bound_case(rnd, point, bits)
            if point not in AT_ZERO or bits not in DENORMALS:
                yield case
    # No star drawn.
    yield make_case(rnd, [exact_star(rnd, 0, 0, -256.0) for _ in range(STARS)], EXACT_MTX,
                    [f2b(v) for v in view], 0, "every star behind")
    for _ in range(16 * count):
        yield random_case(rnd)


SPECS = [Spec("effect_drawStarField", ["i", "i"], "i", cases,
              # The G_NOOP after the loop: each star adds 64 bytes, so the pointer is on a 16-byte boundary there.
              unreachable={"effect_drawStarField": [0x3E0, 0x3E4]}),
         # The main spec above covers the routine's instructions.
         Spec("effect_drawStarField.denormal", ["i", "i"], "i", denormal_cases, entry="effect_drawStarField", cover=[])]
