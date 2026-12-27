"""Measure the triangles of test_raster_tinted_cutout.c on the reference RDP.

Run inside the fidelity image, under an X server, with --reference. The
expected words are the tables between the EXPECTED markers of the C test.
The tinted cycle first appears in Barn graphics task 1069.
"""
import argparse
import array
import ctypes
from pathlib import Path
import re
import struct


def expected():
    text = Path(__file__).with_name("test_raster_tinted_cutout.c").read_text()
    block = text.split("/* BEGIN EXPECTED */")[1].split("/* END EXPECTED */")[0]
    combiners = [int(v, 16) for v in re.search(r"combiners\[2\] = \{([^}]*)\}", block).group(1).split(",")]
    rows = [[int(v, 16) for v in row.split(",")] for row in re.findall(r"\{(0x[0-9a-f, x]+)\}", block)[1:]]
    assert len(rows) == 18 and all(len(row) == 24 for row in rows)
    return list(zip(combiners, (rows[:9], rows[9:])))


def measure(combiner, table):
    from capture_raster_stages import ReferenceRDP
    ref = ReferenceRDP()
    palette = array.array("I", struct.unpack(">8I", struct.pack(">H30x", 0x8a4b)))
    ctypes.memmove(ctypes.addressof(ref.memory) + 0x600000, palette.tobytes(), 32)
    setup = [0xff100123, 0x500000, 0xed008000, 0x488360, 0xef302c0f, 4,
             0xf7000000, 0xfffcfffc, 0xf6484360, 0x8000, 0xfe000000, 0x500000,
             0xff100123, 0x520000, 0xf7000000, 0x42114211, 0xf6484360, 0x8000,
             # Load 16 palette entries at TMEM 0x800, then 2 KiB of zero indices.
             0xfd100000, 0x600000, 0xf5000100, 0x07000000, 0xf0000000, 0x0703c000,
             0xfd100000, 0x610000, 0xf5100000, 0x07000000, 0xf3000000, 0x073ff000,
             # Tile 0: CI4, palette 0, clamped, 16 x 16 texels.
             0xf5400400, 0x00080200, 0xf2000000, 0x0003c03c,
             0xef08ac3f, 0x0f0a3238, 0xfc127e24, combiner,
             0xfa000000, 0x203040ff, 0xfb000000, 0x10204000]
    ref.execute(struct.pack(f">{len(setup)}I", *setup))
    packet = [0]*44
    packet[:10] = [0xcf800020, 0x00200000, 0, 0, 4 << 16, 0, 20 << 16, 0xfffe8000, 0x00c00080, 0x004000ff]
    packet[25] = 0x40000000
    ref.execute(struct.pack(">44I", *packet))
    for y, want in enumerate(table):
        row = list(struct.unpack(">24H", ref.read(0x520000 + y*292*2, 48)))
        assert row == want, (hex(combiner), y, [hex(v) for v in row])
    ref.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", action="store_true", required=True)
    parser.parse_args()
    for combiner, table in expected():
        measure(combiner, table)
    print("The reference RDP draws the expected cutout pixels for both combiners")
