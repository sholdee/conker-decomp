"""boot_decompress and the inflate routines it reaches (conker/src/init/Boot/Inflate/*.s) against the port's one
decoder, port/src/data/inflate.c. The original first runs boot_initInflateFixedTables, as boot_mainThread does; the
port's version of that routine does nothing. The streams are raw deflate from Python's zlib: stored, fixed and
dynamic blocks, and several blocks in one stream. The source is an rzip: a 4-byte size word, then the stream. The
port's ROM converter gives the C that word in host order, so the region's layout turns the first word around."""
import random
import zlib

from harness import Case, Region, Spec

SRC, DST, WORK = 0x80300000, 0x80340000, 0x80380000
SRC_ABOVE = 0x80360000  # a source above the destination: the original bounds its output by src - dst
WORK_SIZE = 0x3000  # the game's work area is 0x2000 bytes; the largest tables need a little more
BSS = [("D_8003BE90", 4), ("gInflateFixedLitTable", 0x8003C858 - 0x8003BE94), ("gInflateFixedDistTable", 0x200)]


def payload(rnd):
    n = rnd.choice([0, 1, 5, 40, 200, 700, rnd.randint(1, 1500)])
    kind = rnd.random()
    if kind < 0.3:
        return bytes(rnd.getrandbits(8) for _ in range(n))  # no matches: literals, often stored
    if kind < 0.6:
        alphabet = bytes(rnd.sample(range(256), rnd.randint(2, 12)))
        return bytes(rnd.choice(alphabet) for _ in range(n))  # a small alphabet: dynamic codes
    word = bytes(rnd.getrandbits(8) for _ in range(rnd.randint(1, 9)))
    return (word * (n // len(word) + 1))[:n]  # long repeats: long lengths and distances


def stream(rnd, data):
    level = rnd.choice([0, 1, 6, 9])
    strategy = rnd.choice([zlib.Z_DEFAULT_STRATEGY, zlib.Z_FIXED, zlib.Z_HUFFMAN_ONLY, zlib.Z_RLE])
    c = zlib.compressobj(level, zlib.DEFLATED, -15, 9, strategy)
    if rnd.random() < 0.3 and len(data) > 4:  # a flush in the middle: more than one block
        k = rnd.randint(1, len(data) - 1)
        return c.compress(data[:k]) + c.flush(zlib.Z_FULL_FLUSH) + c.compress(data[k:]) + c.flush()
    return c.compress(data) + c.flush()


def broken(rnd):
    """An invalid stream that both reject at once: block type 3. Other corrupt streams are left out: with one bit
    of a dynamic header changed (30 cases measured), the original ran for more than 2,000,000 steps or copied from
    before its output buffer in 11 and decoded 2 that the C rejects (port/docs/research/hasm-equiv.md)."""
    return bytes([rnd.choice([0x06, 0x07])]) + bytes(rnd.getrandbits(8) for _ in range(8))


def canonical(lengths):
    """The codes of RFC 1951, 3.2.2, for the given lengths."""
    count = [0] * 16
    for n in lengths:
        count[n] += 1
    count[0], code, nxt = 0, 0, [0] * 16
    for bits in range(1, 16):
        code = (code + count[bits - 1]) << 1
        nxt[bits] = code
    codes = []
    for n in lengths:
        codes.append(nxt[n] if n else None)
        if n:
            nxt[n] += 1
    return codes


def incomplete(rnd):
    """A dynamic block with a code that zlib never writes: one distance code of 1 bit. Both take this single code,
    and its table has an entry with e 99. The literal code is complete: k literals and the end code, all of the
    same length. An incomplete code with unused symbols is left out: the original then reads stale words of its
    frame for the missing codes (it bounds its list of symbols by n, not by the codes that it holds), and no C
    version can give those (port/docs/research/hasm-equiv.md, "boot_decompress and the work area")."""
    bits, nbits = 0, 0

    def put(value, n):
        nonlocal bits, nbits
        bits |= value << nbits
        nbits += n

    def put_code(code, n):  # Huffman codes go in from their first bit
        put(int(format(code, "0%db" % n)[::-1], 2), n)

    size = rnd.choice([1, 3, 7])  # with the end code: 2, 4 or 8 symbols of 1, 2 or 3 bits
    width = {1: 1, 3: 2, 7: 3}[size]
    alphabet = rnd.sample(range(256), size)
    lit = [0] * 257
    for c in alphabet:
        lit[c] = width
    lit[256] = width
    lengths = lit + [1]  # nlen 257, ndist 1
    used = sorted(set(lengths))  # the code-length symbols: 0, 1 and width
    cl = [0] * 19
    for k, sym in enumerate(used):
        cl[sym] = min(k + 1, len(used) - 1)  # 1, 1 or 1, 2, 2: complete
    order = [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15]
    ncode = max(order.index(sym) for sym in used) + 1
    put(1, 1)
    put(2, 2)
    put(0, 5)
    put(0, 5)
    put(ncode - 4, 4)
    for k in range(ncode):
        put(cl[order[k]], 3)
    clc = canonical(cl)
    for n in lengths:
        put_code(clc[n], cl[n])
    litc = canonical(lit)
    data = bytes(rnd.choice(alphabet) for _ in range(rnd.randint(0, 300)))
    for b in data:
        put_code(litc[b], width)
    put_code(litc[256], width)
    return data, bits.to_bytes((nbits + 7) // 8, "little")


def inflate_case(size, compressed, at, note):
    src = size.to_bytes(4, "big") + compressed + bytes(256)  # the decoder may read ahead
    regions = [Region(src, addr=at, layout="w1,b*"),
               Region(bytes([0xA5]) * (size + 64), addr=DST, layout="b", out=True)]
    regions += [Region(bytes(length), name=name, layout="b", scratch=True) for name, length in BSS]
    # The shadow code reads this work area as face flags. The fill shows unwritten bytes.
    regions.append(Region(bytes([0x5A]) * WORK_SIZE, addr=WORK, layout="b", out=True))
    return Case([at, DST, WORK], regions, note=note)


def cases(rnd, count):
    rnd = random.Random(0x1F1A7E)
    for i in range(100 * count):
        if i >= 90 * count:
            data, s = incomplete(rnd)
            note = "%d bytes, a single distance code" % len(data)
        elif i % 3 == 2:
            data, s, note = b"", broken(rnd), "an invalid stream"
        else:
            data = payload(rnd)
            s, note = stream(rnd, data), "%d bytes" % len(data)
        at = SRC_ABOVE if i % 5 == 1 else SRC
        yield inflate_case(len(data), s, at, note)

    # Keep these zlib streams fixed so a compressor update cannot change which paths they cover.
    # Raw zlib output for b"a" * 2500 and b"bc" * 1250, with Z_FULL_FLUSH between them.
    # The second dynamic block must build its tables from the start of the work area.
    two_blocks = bytes.fromhex("ecc1010d000000c2a0acef5fc21c6e400100f066000000ffff"
                              "edc2010900000002a0aff5ff433b02d13400009c19")
    yield inflate_case(5000, two_blocks, SRC, "two dynamic blocks")

    # Raw zlib output for b"\x01\x02\x03\x04" * 32 repeated at offset 25000, with zeros between copies.
    # The second copy uses distance code 29.
    long_distance = (bytes.fromhex("eddd410d00300800b131f0af9960023e6d723a2e7e561cf6")
                     + bytes(24) + bytes.fromhex("965c3e1aa606"))
    yield inflate_case(25128, long_distance, SRC, "distance code 29")


# The instructions that these cases do not reach. They are not classified one by one: most of
# them are in the checks of a dynamic header and of a stored block, which only a corrupt stream reaches.
KNOWN_MISSED = [
    "boot_inflate+0x34", "boot_inflate+0x38", "boot_inflate+0x3C",
    "boot_inflate+0x40", "boot_inflateBlock+0x2C", "boot_inflateDynamic+0x9C", "boot_inflateDynamic+0x184",
    "boot_inflateDynamic+0x1EC", "boot_inflateDynamic+0x1F0", "boot_inflateDynamic+0x1F4", "boot_inflateDynamic+0x1F8",
    "boot_inflateDynamic+0x1FC", "boot_inflateDynamic+0x200", "boot_inflateDynamic+0x204", "boot_inflateDynamic+0x208",
    "boot_inflateDynamic+0x280", "boot_inflateDynamic+0x2EC", "boot_inflateStored+0xD4", "boot_inflateStored+0xFC",
    "boot_inflateStored+0x100", "boot_huftBuild+0xBC", "boot_huftBuild+0x1D8",
]

SPECS = [Spec("boot_decompress", ["i", "i", "i"], "i", cases, setup=["boot_initInflateFixedTables"],
              cover=["boot_decompress", "boot_inflateStream", "boot_inflate", "boot_inflateBlock",
                     "boot_inflateDynamic", "boot_inflateFixed", "boot_inflateStored", "boot_huftBuild",
                     "boot_inflateCodes"], known_missed=KNOWN_MISSED)]
