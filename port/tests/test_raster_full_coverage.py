"""Measure the triangle of test_raster_full_coverage.c on the reference RDP.

Run inside the fidelity image, under an X server, with --reference. The
expected words are the table between the EXPECTED markers of the C test.
The cycle is 0x082c3f / 0x00552278 with combiner 0x457e8a / 0x55fdf8fc,
which first appears in Barn graphics task 1069.
"""
import argparse
from pathlib import Path
import re
import struct


def expected():
    text = (Path(__file__).with_name("test_raster_full_coverage.c")).read_text()
    table = text.split("/* BEGIN EXPECTED */")[1].split("/* END EXPECTED */")[0]
    rows = re.findall(r"\{(0x[0-9a-f, x]+)\}", table)
    return [[int(v, 16) for v in row.split(",")] for row in rows]


def measure():
    from capture_raster_stages import ReferenceRDP
    ref = ReferenceRDP()
    setup = [0xff100123, 0x500000, 0xed008000, 0x488360, 0xef302c0f, 4,
             0xf7000000, 0xfffcfffc, 0xf6484360, 0x8000, 0xfe000000, 0x500000,
             0xff100123, 0x520000, 0xf7000000, 0x42114211, 0xf6484360, 0x8000,
             0xef082c3f, 0x00552278, 0xfc457e8a, 0x55fdf8fc, 0xfa000000, 0x000000ff, 0xfb000000, 0x000000ff]
    ref.execute(struct.pack(f">{len(setup)}I", *setup))
    packet = [0]*28
    packet[:10] = [0xcd800020, 0x00200000, 0, 0, 4 << 16, 0, 20 << 16, 0xfffe8000, 0x00a00060, 0x003000c0]
    ref.execute(struct.pack(">28I", *packet))
    table = expected()
    assert len(table) == 9 and all(len(row) == 24 for row in table)
    for y, want in enumerate(table):
        row = list(struct.unpack(">24H", ref.read(0x520000 + y*292*2, 48)))
        assert row == want, (y, [hex(v) for v in row])
    ref.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", action="store_true", required=True)
    parser.parse_args()
    measure()
    print("The reference RDP draws the expected full-coverage pixels")
