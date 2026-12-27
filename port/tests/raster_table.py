"""Measure the cases of test_raster_table.c on the reference RDP.

Run inside the fidelity image, under an X server:

    test_raster_table port/tests/raster_corpus.tsv --emit > cases.txt
    python3 -B raster_table.py --reference cases.txt > table.tsv
    test_raster_table port/tests/raster_corpus.tsv table.tsv --write > port/tests/raster_table.tsv

Each case sets the modes, the colour registers and the memory under one
triangle, then draws it. The scissor is the whole 32 x 16 image, unless a case sets scissor= (left, top, right and
bottom in whole pixels; only cases of test_rect_table.c set it). The script writes the reference hash of the colour
and depth words, both hidden bit planes and the noise state. The hidden bits
and the noise state are read from the pinned instrument's state at fixed
offsets, as capture_raster_stages.py does. This reads no instrument source.
"""
import argparse
import ctypes as c
import hashlib
import struct
import sys

WIDTH, HEIGHT = 32, 16
PIXELS = WIDTH * HEIGHT
COLOR, DEPTH = 0x100000, 0x110000
PALETTE, INDICES, TEXELS = 0x600000, 0x610000, 0x620000
# The scratch colour image of the primer of a case with a carried value (carry=, primer=).
SCRATCH = 0x130000


def fnv(h, value, size):
    for i in range(size):
        h ^= (value >> (8 * (size - 1 - i))) & 255
        h = (h * 0x100000001b3) & 0xffffffffffffffff
    return h


def parse(line):
    name, *fields = line.split()
    case = {"name": name}
    for field in fields:
        key, value = field.split("=")
        case[key] = value
    case["rdp"] = [int(word, 16) for word in case["rdp"].split(",")]
    if "tmem" in case:
        case["tmem"] = [int(word, 16) for word in case["tmem"].split(",")]
    if "primer" in case:
        case["primer"] = [int(word, 16) for word in case["primer"].split(",")]
        case["carry"] = int(case["carry"], 16)
    case["texels"] = [int(word, 16) for word in case["texels"].split(",")]
    if "scissor" in case:
        # A rectangle case with its own scissor (test_rect_table.c): left, top, right and bottom in whole pixels.
        case["scissor"] = [int(v) for v in case["scissor"].split(",")]
    if "texels4" in case:
        # A case with eight tiles: the texels of tiles 4 to 7.
        case["texels"] += [int(word, 16) for word in case.pop("texels4").split(",")]
    for key in ("seed", "color", "depth"):
        case[key] = int(case[key], 16)
    for key in ("coverage", "delta"):
        case[key] = int(case[key])
    return case


def pattern(i):
    """The colour image of a case with pattern=1, as patternColor in test_raster_table.c."""
    return (((i * 40503 + 0x2f1b) & 0xffffffff) * 0x9e3779b1 & 0xffffffff) >> 16


def layout_texels():
    """The generated texels of the layout cases, as texels in test_rect_table.c. layoutTexels in
    test_raster_table.c makes the first 8192 bytes."""
    data, x = bytearray(32768), 1
    for i in range(len(data)):
        x = (x * 1103515245 + 12345) & 0xffffffff
        data[i] = (x >> 16) & 255
    return bytes(data)


def targets(image8=False, scissor=(0, 0, WIDTH, HEIGHT)):
    """The colour image (RGBA16, or CI8 for a case with image=8), the depth image and the scissor (left, top, right
    and bottom in whole pixels: the whole image unless the case sets scissor=)."""
    left, top, right, bottom = scissor
    return [(0xff480000 if image8 else 0xff100000) | (WIDTH - 1), COLOR, 0xfe000000, DEPTH,
            0xed000000 | ((left * 4) << 12) | (top * 4), ((right * 4) << 12) | (bottom * 4), 0xe7000000, 0]


def texture_setup(lookup, tiles=4, image8=False, scissor=(0, 0, WIDTH, HEIGHT)):
    words = [0xef302c0f, 0x00000004,
             # The palette entries at TMEM 0x800: one bank of 16 for each tile.
             0xfd100000, PALETTE, 0xf5000100, 0x07000000, 0xf0000000, 0x07000000 | ((16 * tiles - 1) << 14),
             # 2 KiB of zero colour indices at TMEM 0.
             0xfd100000, INDICES, 0xf5100000, 0x07000000, 0xf3000000, 0x073ff000]
    for tile in range(tiles):
        # An 8 x 8 RGBA16 tile of one texel value at TMEM 0x100 + 0x80 * tile.
        base = (0x100 + 0x80 * tile) // 8
        words += [0xfd100000, TEXELS + 0x80 * tile, 0xf5100000 | base, 0x07000000, 0xf3000000, 0x0703f000]
    for tile in range(tiles):
        if lookup:
            # CI4, palette bank = tile, 16 x 16, clamped.
            words += [0xf5400200, (tile << 24) | (tile << 20) | 0x080200, 0xf2000000, (tile << 24) | 0x03c03c]
        else:
            base = (0x100 + 0x80 * tile) // 8
            words += [0xf5100400 | base, (tile << 24) | 0x080200, 0xf2000000, (tile << 24) | 0x01c01c]
    return words + targets(image8, scissor)


def measure(lines):
    from capture_raster_stages import ReferenceRDP
    ref = ReferenceRDP()
    plugin = "/opt/m64p/mupen64plus-video-angrylion-plus.so"
    with open(plugin, "rb") as f:
        assert hashlib.sha256(f.read()).hexdigest() == \
            "ce6c19eda7e1475fb4404a9e32c2a6b0b585e820defb51381384e65634033fc4"
    state = c.addressof(c.c_ubyte.in_dll(ref.video, "state"))
    # The same offsets as capture_raster_stages.py, from nm -S on this instrument.
    hidden = state + 0xbf6780 - 0x72500
    noise = c.c_uint32.from_address(state + 99508)

    def write(address, data):
        # RDRAM holds host-order 32-bit words.
        words = struct.unpack(f">{len(data)//4}I", data)
        c.memmove(c.addressof(ref.memory) + address, struct.pack(f"={len(words)}I", *words), len(data))

    for line in lines:
        case = parse(line)
        tiles = len(case["texels"])
        palette = b"".join(struct.pack(">H", case["texels"][bank]) * 16 for bank in range(tiles))
        write(PALETTE, palette)
        write(INDICES, bytes(2048))
        for tile in range(tiles):
            write(TEXELS + 0x80 * tile, struct.pack(">H", case["texels"][tile]) * 64)
        # An 8-bit colour image (image=8) holds PIXELS bytes: the bytes of color, the high byte on even pixels.
        image8 = case.get("image") == "8"
        if "pattern" in case:
            write(COLOR, struct.pack(f">{PIXELS}H", *[pattern(i) for i in range(PIXELS)]))
        else:
            write(COLOR, struct.pack(">H", case["color"]) * (PIXELS // 2 if image8 else PIXELS))
        write(DEPTH, struct.pack(">H", case["depth"]) * PIXELS)
        c.memset(hidden + COLOR // 2, case["coverage"], PIXELS)
        c.memset(hidden + DEPTH // 2, case["delta"], PIXELS)
        clip = case.get("scissor", (0, 0, WIDTH, HEIGHT))
        if "tmem" in case:
            # A layout case loads its own texture memory from the generated texels.
            write(TEXELS, layout_texels())
            setup = case["tmem"] + targets(image8, clip)
        else:
            setup = texture_setup((case["rdp"][0] >> 15) & 1, tiles, image8, clip)
        ref.execute(struct.pack(f">{len(setup)}I", *setup))
        if "primer" in case:
            # The carried memory colour (raster.h): a one-cycle draw with image read over a scratch image of the
            # value leaves it, whatever pixel it reads last.
            write(SCRATCH, struct.pack(">H", case["carry"]) * (2 * PIXELS))
            ref.execute(struct.pack(f">{len(case['primer'])}I", *case["primer"]))
        noise.value = case["seed"]
        ref.execute(struct.pack(f">{len(case['rdp'])}I", *case["rdp"]))
        if image8:
            color = ref.read(COLOR, PIXELS)
            old = struct.pack(">H", case["color"]) * (PIXELS // 2)
        else:
            color = struct.unpack(f">{PIXELS}H", ref.read(COLOR, PIXELS * 2))
            old = [pattern(i) for i in range(PIXELS)] if "pattern" in case else [case["color"]] * PIXELS
        depth = struct.unpack(f">{PIXELS}H", ref.read(DEPTH, PIXELS * 2))
        # An 8-bit case leaves the hidden bits of the colour image out of the hash and the changed count: the port
        # keeps none for an 8-bit image, because nothing reads them (raster.h).
        coverage = [v & 3 for v in c.string_at(hidden + COLOR // 2, PIXELS)]
        delta = [v & 3 for v in c.string_at(hidden + DEPTH // 2, PIXELS)]
        h = 0xcbf29ce484222325
        for values, size in ((color, 1 if image8 else 2), (depth, 2), ([] if image8 else coverage, 1), (delta, 1)):
            for value in values:
                h = fnv(h, value, size)
        h = fnv(h, noise.value, 4)
        changed = sum(color[i] != old[i] or depth[i] != case["depth"]
                      or (not image8 and coverage[i] != case["coverage"]) or delta[i] != case["delta"]
                      for i in range(PIXELS))
        text = 0xcbf29ce484222325
        for ch in line.encode():
            text = fnv(text, ch, 1)
        print(f"{case['name']}\t{text:016x}\t{h:016x}\t{changed}")
    ref.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--reference", action="store_true", required=True)
    parser.add_argument("cases", type=argparse.FileType("r"))
    args = parser.parse_args()
    print("# Generated by raster_table.py --reference and test_raster_table --write. Columns: case,")
    print("# input hash, reference hash, changed pixels, native status (exact, pending or differs),")
    print("# native error of a pending case (or -).")
    measure([line.rstrip("\n") for line in args.cases if line.strip()])


if __name__ == "__main__":
    main()
