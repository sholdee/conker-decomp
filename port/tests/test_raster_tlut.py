"""Measure the texture-only triangle of test_raster_tlut.c on the reference RDP.

Run inside the fidelity image, under an X server, with --reference. The
palette has one RGBA16 entry, 0x8a4b. A 4-bit color-index texture of zeros
selects it. The cycle is 0x08ac0f / 0x0f0a4004 with combiner
0xffffff / 0xfffcf279, which first appears in Barn graphics task 1069.
"""
import argparse
import array
import ctypes
import struct

LEFT, WIDTH, HEIGHT = 4, 16, 4
# The same table as test_raster_tlut.c: rows 0 to 3, x & 3 = 0 to 3.
EXPECTED = [[0x928d, 0x8a4b, 0x928b, 0x8a4b],
            [0x8a4b, 0x924b, 0x8a4b, 0x924b],
            [0x924b, 0x8a4b, 0x924b, 0x8a4b],
            [0x8a4b, 0x928b, 0x8a4b, 0x928d]]


def measure():
    from capture_raster_stages import ReferenceRDP
    ref = ReferenceRDP()
    palette = array.array("I", struct.unpack(">8I", struct.pack(">H30x", 0x8a4b)))
    ctypes.memmove(ctypes.addressof(ref.memory) + 0x600000, palette.tobytes(), 32)
    setup = [0xff100123, 0x500000, 0xed008000, 0x488360, 0xef302c0f, 4,
             0xf7000000, 0xfffcfffc, 0xf6484360, 0x8000, 0xfe000000, 0x500000,
             0xff100123, 0x520000,
             # Load 16 palette entries at TMEM 0x800, then 2 KiB of zero indices.
             0xfd100000, 0x600000, 0xf5000100, 0x07000000, 0xf0000000, 0x0703c000,
             0xfd100000, 0x610000, 0xf5100000, 0x07000000, 0xf3000000, 0x073ff000,
             # Tile 0: CI4, palette 0, clamped, 16 x 16 texels.
             0xf5400400, 0x00080200, 0xf2000000, 0x0003c03c,
             0xef08ac0f, 0x0f0a4004, 0xfcffffff, 0xfffcf279]
    ref.execute(struct.pack(f">{len(setup)}I", *setup))
    packet = [0]*44
    packet[:10] = [0xcf800010, 0x00100000, (LEFT+WIDTH) << 16, 0, LEFT << 16, 0, (LEFT+WIDTH) << 16, 0,
                   0x00ff00ff, 0x00ff00ff]
    packet[25] = 0x40000000
    ref.execute(struct.pack(">44I", *packet))
    for y in range(HEIGHT+1):
        row = struct.unpack(">24H", ref.read(0x520000 + y*292*2, 48))
        for x in range(2, 24):
            inside = y < HEIGHT and LEFT <= x < LEFT+WIDTH
            want = EXPECTED[y & 3][x & 3] if inside else 0
            assert row[x] == want, (x, y, hex(row[x]), hex(want))
    depth = struct.unpack(">24H", ref.read(0x500000, 48))
    assert all(z == 0xfffc for z in depth[2:]), depth
    ref.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", action="store_true", required=True)
    parser.parse_args()
    measure()
    print("The reference RDP draws the expected RGBA16 lookup-table pixels")
