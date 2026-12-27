"""The bit reader and the Huffman decoders of conker/src/game/Audio/Mp3Decoder/mp3huffman.s against
port/src/asm/mp3huffman.c.

mp3_getBits: a stream of random bytes, a bit position at each bit of a byte and far into the stream, and every n
from 0 to 32 with edges (n = 0 gives the whole shifted word, n above 32 and below 0 wrap the shift count). The
trap inputs: a bit position near 2^31 with a buffer placed so that the read stays in the RAM window, and an n near
-2^31, where `add` or `sub` overflows.

mp3_decodeBigValues and mp3_decodeCount1: a random Huffman tree in the ROM's node form (4 bytes: the step to each
child in nodes, then x and y as signed bytes; x = -1 for an inner node), the table's 256-byte slices of the lookup
file (values, and lengths at +0x2200), filled from the tree for short codes or at random, with lengths of 0 that
force the tree walk and lengths above 8. Leaves with x and y of 0, 15, other nibbles and negative bytes. linbits 0
to 13 with edges up to 32; end - line of 0, odd and negative; count1 ends near 576 lines and at each bit."""

from gen import INT_EDGES, words_be
from harness import Case, Region, Spec

SPECS = []

BUF, ROOTS, LOOKUP, TREE, VAL, SIGN, PTRS = (0x80600000, 0x80610000, 0x80620000, 0x80630000, 0x80640000,
                                             0x80650000, 0x80660000)
SENT = 0xA5


def stream(rnd, n):
    k = rnd.random()
    if k < 0.1:
        return bytes([rnd.choice([0, 0xFF])] * n)
    if k < 0.2:
        return bytes(rnd.choice([0, 0xFF, 0x80, 0x01, 0x55]) for _ in range(n))
    return bytes(rnd.getrandbits(8) for _ in range(n))


# mp3_getBits ---------------------------------------------------------------------------------------------------
def get_bits_cases(rnd, count):
    for _ in range(1500 * count):
        k = rnd.random()
        if k < 0.04:  # a bit position near 2^31: the add of n overflows, the buffer keeps the read in the window
            bit = rnd.randint(0x7FFFFF00, 0x7FFFFFFF)
            buf = (BUF - (bit >> 3)) & 0xFFFFFFFF
            n = rnd.randint(0, 0x100)
        else:
            bit = rnd.choice([0, 1, 7, 8, 9, 15, 31, 32, 0x7FF8]) if rnd.random() < 0.2 else rnd.randrange(0x400)
            buf = BUF
            n = rnd.randint(0, 32) if rnd.random() < 0.8 else rnd.choice(INT_EDGES + [33, 40, 63, 64, 0xFFFFFFE0,
                                                                                         0x80000020, 0x80000021])
        regions = [Region(stream(rnd, (bit >> 3) + 4 if buf == BUF else 4), addr=BUF, layout="b"),
                   Region(words_be([bit]), addr=PTRS, out=True)]
        yield Case([buf, PTRS, n], regions, note="bit %d n %d" % (bit, n if n < 0x80000000 else n - (1 << 32)))


SPECS.append(Spec("mp3_getBits", ["i", "i", "i"], "i", get_bits_cases))


# The Huffman tables ------------------------------------------------------------------------------------------------
def leaf_value(rnd, count1):
    k = rnd.random()
    if k < 0.15:
        return rnd.choice([0, 15, 1, 14, 0x80, 0xFE, 0x7F, 0x10])  # 0xFF (-1) marks an inner node
    if count1:
        return rnd.randrange(16)
    return rnd.choice([0, 0, 15, 15]) if rnd.random() < 0.3 else rnd.randrange(16)


def tree(rnd, count1):
    """A full binary tree with random shape, in preorder. Returns the node bytes and the codes (bits, x, y)."""
    nleaves = rnd.choice([2, 3, 4, 8, 16, 36]) if rnd.random() < 0.3 else rnd.randint(2, 40)
    nodes, codes = [], []

    def build(code, leaves):
        i = len(nodes)
        nodes.append(None)
        if leaves == 1 or len(code) >= 19:
            x, y = leaf_value(rnd, count1), leaf_value(rnd, count1)
            nodes[i] = [rnd.getrandbits(8), rnd.getrandbits(8), x, y]
            codes.append((code, x, y))
            return
        left = rnd.randint(1, leaves - 1)
        nodes[i] = [0, 0, 0xFF, rnd.getrandbits(8)]
        nodes[i][0] = len(nodes) - i
        build(code + "0", left)
        nodes[i][1] = len(nodes) - i
        build(code + "1", leaves - left)

    build("", nleaves)
    assert all(n[0] < 256 and n[1] < 256 for n in nodes)
    return bytes(b for n in nodes for b in n), codes


def lookup(rnd, codes):
    """The value table and the length table of one table: from the codes of at most 8 bits, or at random."""
    vals, lens = bytearray(256), bytearray(256)
    mode = rnd.random()
    for b in range(256):
        bits = format(b, "08b")
        hit = [c for c in codes if bits.startswith(c[0]) and len(c[0]) <= 8]
        if mode < 0.15:
            lens[b] = 0  # always the tree walk
        elif mode < 0.25:
            lens[b] = rnd.choice([0, 1, 7, 8, 9, 16, 255])
            vals[b] = rnd.getrandbits(8)
        elif hit and rnd.random() < 0.95:
            code, x, y = hit[0]
            lens[b] = len(code)
            vals[b] = (y & 0xF) << 4 | (x & 0xF)
    return bytes(vals), bytes(lens)


def huff_regions(rnd, table, count1):
    nodes, codes = tree(rnd, count1)
    vals, lens = lookup(rnd, codes)
    depth = max([len(c[0]) for c in codes] + list(lens))  # the longest step of one code, by the tree or the lookup
    roots = [rnd.getrandbits(32) for _ in range(34)]
    roots[table] = TREE
    return depth, [Region(words_be(roots), addr=ROOTS),
                   Region(vals, addr=LOOKUP + table * 256, layout="b"),
                   Region(lens, addr=LOOKUP + 0x2200 + table * 256, layout="b"),
                   Region(nodes, addr=TREE, layout="b"),
                   Region(words_be([ROOTS]), name="gMp3HuffTreeRoots"),
                   Region(words_be([LOOKUP]), name="gMp3HuffLookup")]


def out_regions(nvals, nsigns):
    return [Region(words_be([VAL, SIGN]), addr=PTRS + 4, out=True),
            Region(bytes([SENT]) * (2 * nvals), addr=VAL, layout="h", out=True),
            Region(bytes([SENT]) * nsigns, addr=SIGN, layout="b", out=True)]


def start_bit(rnd):
    return rnd.choice([0, 1, 7, 8, 13]) if rnd.random() < 0.3 else rnd.randrange(64)


def big_values_cases(rnd, count):
    for _ in range(1500 * count):
        table = rnd.randrange(34)
        depth, regions = huff_regions(rnd, table, False)
        bit = start_bit(rnd)
        line = rnd.choice([0, 0, 2, 100, 574]) if rnd.random() < 0.5 else rnd.randrange(0, 576, 2)
        pairs = rnd.choice([0, 1, 1, 2, 3, 8, 30])
        end = line + 2 * pairs - (1 if rnd.random() < 0.15 else 0)
        if rnd.random() < 0.05:
            end = line - rnd.randint(0, 4)
        linbits = rnd.choice([0, 0, 1, 2, 13]) if rnd.random() < 0.5 else rnd.choice(
            list(range(14)) + [16, 25, 26, 31, 32])
        n = max(pairs, 0)
        size = (bit + n * 2 * (depth + 34)) // 8 + 48
        regions += [Region(stream(rnd, size), addr=BUF, layout="b"),
                    Region(words_be([bit]), addr=PTRS, out=True)] + out_regions(2 * n, 2 * n)
        yield Case([BUF, PTRS, table, line, linbits, end, PTRS + 4, PTRS + 8], regions,
                   note="table %d line %d end %d linbits %d depth %d" % (table, line, end, linbits, depth))


def count1_cases(rnd, count):
    for _ in range(1500 * count):
        table = rnd.randrange(34)
        depth, regions = huff_regions(rnd, table, True)
        bit = start_bit(rnd)
        line = rnd.choice([0, 572, 573, 574, 575, 576, 580]) if rnd.random() < 0.3 else rnd.randrange(0, 576, 2)
        span = rnd.choice([0, 1, 2, 4, 5, 40, 200]) if rnd.random() < 0.4 else rnd.randint(-3, 120)
        end = bit + span
        iters = min(max(0, (0x240 - line + 3) // 4), max(0, span) + 1)
        size = (bit + max(span, 0) + depth + 40) // 8 + 48
        regions += [Region(stream(rnd, size), addr=BUF, layout="b"),
                    Region(words_be([bit]), addr=PTRS, out=True)] + out_regions(4 * iters, 4 * iters)
        yield Case([BUF, PTRS, table, line, end, PTRS + 4, PTRS + 8], regions,
                   note="table %d line %d bit %d end %d depth %d" % (table, line, bit, end, depth))


SPECS.append(Spec("mp3_decodeBigValues", ["i"] * 8, "i", big_values_cases,
                  cover=["mp3_decodeBigValues", "mp3_decodeHuffCode", "mp3_getBitsReg"]))
SPECS.append(Spec("mp3_decodeCount1", ["i"] * 7, "i", count1_cases,
                  cover=["mp3_decodeCount1", "mp3_decodeHuffCode", "mp3_getBitsReg"]))
