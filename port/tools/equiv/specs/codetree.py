"""Build the quadtree bitmap's code tree and row offsets (Zone/CodeTree/codetree.s)."""
import callees
from gen import words_be
from harness import Case, Region, Spec, STACK

CELLS, STREAM, TREE, ROWS = 0x80700000, 0x80702000, 0x80704000, 0x80706000


def random_codes(rnd):
    # Split leaves to make a prefix-free code, then let the insertion order vary.
    leaves = [(0, 0)]
    for _ in range(rnd.choice([1, 2, 3, 7, 15, 31])):
        code, length = leaves.pop(rnd.randrange(len(leaves)))
        leaves += [(code * 2, length + 1), (code * 2 + 1, length + 1)]
    return dict(zip(rnd.sample(range(256), len(leaves)), leaves))


def case(codes, symbols, stride, height, name):
    table = [0] * 512
    for symbol, code in codes.items():
        table[2 * symbol:2 * symbol + 2] = code
    # The allocation can be larger than the tree. The fill makes unexpected writes visible.
    capacity = 6 * (1 + sum(length for _, length in codes.values()) + 3)
    bits, length = 0, 0
    for symbol in symbols:
        code, width = codes[symbol]
        bits = (bits << width) | code
        length += width
    padding = (-length) & 7
    stream = (bits << padding).to_bytes((length + padding) // 8, "big") + bytes([0xA5] * 4)
    # The wrapper loads the caller's next stack word into s3 after the tree build. It never reads s3 again.
    regions = [Region(words_be([0xD00D0000 + 256 * height + stride]), addr=STACK + 16),
               Region(words_be([capacity] + table + [0]), addr=CELLS),
               Region(stream, addr=STREAM, layout="b"),
               Region(bytes([0xA5] * capacity), addr=TREE, layout="h", out=True),
               Region(bytes([0x5A] * (4 * height + 8)), addr=ROWS, layout="h", out=True)]
    regions += [Region(words_be([0]), name=n, out=True)
                for n in ("D_800BE5D0", "D_800BE5D4", "gBitmapCodeTree")]
    regions += callees.regions([TREE, ROWS], 2)
    return Case([stride, height, STREAM, CELLS], regions, note=name)


def cases(rnd, count):
    yield case({0: (0, 1)}, [0], 1, 1, "a single symbol and row")
    yield case({255: (0, 1), 0: (2, 2), 1: (3, 2)}, [255, 0, 1] * 3, 3, 3,
               "symbol 255, mixed code lengths, word and byte boundaries")
    yield case({0: (0xFFFFFFFE, 32), 1: (0xFFFFFFFF, 32), 255: (0, 1)}, [0, 1, 255, 1], 2, 2,
               "a 32-bit code and 31 shared prefix bits")
    for _ in range(240 * count):
        stride, height = rnd.choice([1, 2, 7, 8, 16, 32]), rnd.choice([1, 2, 3, 5, 9])
        codes = random_codes(rnd)
        symbols = rnd.choices(tuple(codes), k=stride * height)
        yield case(codes, symbols, stride, height, "%d rows, %d symbols per row, %d codes" % (
            height, stride, len(codes)))


SPECS = [Spec("func_150183D0", ["i"] * 4, "v", cases,
              cover=["func_150183D0", "func_15018470", "func_150184B8", "zone_buildCodeTree",
                     "func_150185D4", "func_1501863C", "func_150186A0", "func_150186B0"],
              cover_end={"func_150186B0": ("func_150186B0", 0x18)},
              callees=["allocate_memory"])]
