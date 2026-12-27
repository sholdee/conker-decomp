"""colourfb_toGreyscale (conker/src/game/Effects/Greyscale/greyscale.s) against port/src/asm/greyscale.c.

The routine changes the 16-bit pixels from start up to end in steps of 16 bytes: each pixel keeps its green and its
coverage bit, and gets its green as red and as blue. It is a do-while loop with a signed compare (slt), so it always
changes the first 16 bytes, and its last step can pass end by up to 15 bytes. It uses no float.

Each case gives one region of pixels, in host order by 16-bit elements (layout "h"), as the port keeps a framebuffer.
The region also holds 32 bytes before start and 32 bytes after the last step, so that a write outside the steps is a
difference. The pixels are made up: random values, every 16-bit value, and one bit set or clear in each of the eight
pixels of a step.

The cases:
- the game's call (smokeemitter.c): a framebuffer of 0x1ECC0 bytes (292 x 216 pixels)
- every 16-bit value once, forward and backward, so each value meets two places in a step
- one bit set (the others 0) and one bit clear (the others 1) in each of the eight pixels of a step: a bit that
  moves into the next pixel shows
- end at start + 0 to + 48 bytes, and below start, with start on a 16-byte boundary and 8 bytes past one
- random starts (on an 8-byte boundary), lengths and pixels

Not in the cases: a start that is not on an 8-byte boundary (ld traps on the N64; the framebuffers are on 64-byte
boundaries), and addresses outside the RAM window (the port's RAM is at 0x80000000 to 0x807FFFFF, where slt and an
unsigned compare agree, and addi cannot overflow)."""
from harness import Case, Region, Spec

FB = 0x80400000
GAME_SIZE = 0x1ECC0  # smokeemitter.c: colourfb_toGreyscale(framebuffer, framebuffer + 0x1ECC0)
GUARD = 32


def steps_end(start, end):
    """The address after the last 16 bytes that the routine changes."""
    n = 1
    while start + 16 * n < end:
        n += 1
    return start + 16 * n


def pixels_be(values):
    return b"".join((v & 0xFFFF).to_bytes(2, "big") for v in values)


def make_case(start, end, data_from, note):
    """data_from(n): n bytes of pixels for [start - GUARD, last step + GUARD)."""
    low, high = start - GUARD, steps_end(start, end) + GUARD
    data = data_from(high - low)
    assert len(data) == high - low
    return Case([start, end], [Region(data, addr=low, layout="h", out=True)], note=note)


def random_bytes(rnd):
    return lambda n: rnd.randbytes(n)


def around(core, rnd):
    """Random guards around the given pixel bytes."""
    return lambda n: rnd.randbytes(GUARD) + core + rnd.randbytes(n - GUARD - len(core))


def single_bits():
    """For each of the 8 pixels of a step and each of the 16 bits: a step with that bit set and the other pixels 0,
    then a step with that bit clear and the other pixels 0xFFFF."""
    values = []
    for lane in range(8):
        for bit in range(16):
            values += [1 << bit if i == lane else 0 for i in range(8)]
            values += [0xFFFF ^ (1 << bit) if i == lane else 0xFFFF for i in range(8)]
    return values


def cases(rnd, count):
    yield make_case(FB, FB + GAME_SIZE, random_bytes(rnd), "the game's call: 0x1ECC0 bytes")
    every = list(range(0x10000))
    yield make_case(FB, FB + 0x20000, around(pixels_be(every), rnd), "every 16-bit value, forward")
    yield make_case(FB, FB + 0x20000, around(pixels_be(every[::-1]), rnd), "every 16-bit value, backward")
    bits = pixels_be(single_bits())
    yield make_case(FB, FB + len(bits), around(bits, rnd), "one bit set or clear in each pixel of a step")
    yield make_case(FB, FB + 64, around(bytes(64), rnd), "all 0")
    yield make_case(FB, FB + 64, around(b"\xff" * 64, rnd), "all 1")
    for offset in (0x40, 0x48):  # on a 16-byte boundary, and 8 bytes past one (ld needs only 8)
        for size in (0, 1, 2, 7, 8, 9, 15, 16, 17, 24, 31, 32, 33, 48, -1, -8, -16, -1000):
            start = FB + 0x2000 + offset
            yield make_case(start, start + size, random_bytes(rnd), "start +0x%x, end at start %+d" % (offset, size))
    for _ in range(40 * count):
        start = FB + 8 * rnd.randrange(0x400)
        k = rnd.random()
        if k < 0.1:
            size = -rnd.randrange(1, 0x10000)
        elif k < 0.6:
            size = rnd.randrange(0, 64)
        else:
            size = rnd.randrange(0, 4096)
        yield make_case(start, start + size, random_bytes(rnd), "random: start %08x, end at start %+d" % (start, size))


SPECS = [Spec("colourfb_toGreyscale", ["i", "i"], "v", cases)]
