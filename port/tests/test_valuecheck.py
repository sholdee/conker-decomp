"""Unit tests of port/tools/valuecheck.py on small dumps made here (no ROM, no game data)."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import valuecheck  # noqa: E402

# A readelf dump of one struct {short a; float b; char *p; unsigned char c[2];} named S, in the form that
# `readelf --debug-dump=info --wide` prints.
DWARF = """\
 <1><10>: Abbrev Number: 1 (DW_TAG_base_type)
    <11>   DW_AT_byte_size   : (data1) 2
    <12>   DW_AT_encoding    : (data1) 5	(signed)
    <13>   DW_AT_name        : (string) short
 <1><20>: Abbrev Number: 1 (DW_TAG_base_type)
    <21>   DW_AT_byte_size   : (data1) 4
    <22>   DW_AT_encoding    : (data1) 4	(float)
    <23>   DW_AT_name        : (string) float
 <1><30>: Abbrev Number: 1 (DW_TAG_base_type)
    <31>   DW_AT_byte_size   : (data1) 1
    <32>   DW_AT_encoding    : (data1) 8	(unsigned char)
    <33>   DW_AT_name        : (string) unsigned char
 <1><40>: Abbrev Number: 2 (DW_TAG_pointer_type)
    <41>   DW_AT_byte_size   : (data1) 4
    <42>   DW_AT_type        : (ref4) <0x30>
 <1><50>: Abbrev Number: 3 (DW_TAG_array_type)
    <51>   DW_AT_type        : (ref4) <0x30>
 <2><52>: Abbrev Number: 4 (DW_TAG_subrange_type)
    <53>   DW_AT_upper_bound : (data1) 1
 <1><60>: Abbrev Number: 5 (DW_TAG_structure_type)
    <61>   DW_AT_name        : (string) S
    <62>   DW_AT_byte_size   : (data1) 16
 <2><63>: Abbrev Number: 6 (DW_TAG_member)
    <64>   DW_AT_name        : (string) a
    <65>   DW_AT_type        : (ref4) <0x10>
    <66>   DW_AT_data_member_location: (data1) 0
 <2><67>: Abbrev Number: 6 (DW_TAG_member)
    <68>   DW_AT_name        : (string) b
    <69>   DW_AT_type        : (ref4) <0x20>
    <6a>   DW_AT_data_member_location: (data1) 4
 <2><6b>: Abbrev Number: 6 (DW_TAG_member)
    <6c>   DW_AT_name        : (string) p
    <6d>   DW_AT_type        : (ref4) <0x40>
    <6e>   DW_AT_data_member_location: (data1) 8
 <2><6f>: Abbrev Number: 6 (DW_TAG_member)
    <70>   DW_AT_name        : (string) c
    <71>   DW_AT_type        : (ref4) <0x50>
    <72>   DW_AT_data_member_location: (data1) 12
"""


def s_bytes(order, base, a, b, p, c):
    return struct.pack(order + "h2xfI2B2x", a, b, base + p if p else 0, *c)


class ValueCheckTest(unittest.TestCase):
    def test_layout_from_dwarf(self):
        fields, size = valuecheck.Layouts(DWARF).fields("S")
        self.assertEqual(size, 16)
        self.assertEqual(fields, [("a", 0, "s16"), ("b", 4, "f32"), ("p", 8, "ptr"), ("c[0]", 12, "u8"),
                                  ("c[1]", 13, "u8")])

    def test_written_layout(self):
        fields, size = valuecheck.written("x:u16,pad:u8*2,y:s32")
        self.assertEqual(size, 8)
        self.assertEqual(fields, [("x", 0, "u16"), ("pad[0]", 2, "u8"), ("pad[1]", 3, "u8"), ("y", 4, "s32")])
        with self.assertRaises(ValueError):
            valuecheck.written("x:u8,y:u32")  # not aligned

    def test_compare_and_addresses(self):
        rbase, pbase = 0x80001000, 0x80802000
        ref = valuecheck.Mem([(0x80000000, bytes(0x1000) + s_bytes(">", rbase, -3, 1.5, 0x10, (7, 8)))], ">")
        pdata = s_bytes("<", pbase, -3, 1.5, 0x10, (7, 9))
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "p.pdmp"
            path.write_bytes(b"PDMP" + struct.pack("<II", pbase, len(pdata)) + pdata
                             + struct.pack("<II", 0x80900000, 4) + struct.pack("<I", pbase))
            port = valuecheck.port_dump(path)
        self.assertEqual(valuecheck.address("*gPtr", {"gPtr": 0x80900000}, port), pbase)
        self.assertEqual(valuecheck.address("(*gPtr+4)+2", {"gPtr": 0x80900000}, port), pbase + 6)
        self.assertEqual(valuecheck.address("0x80001000+-16", {}, ref), rbase - 16)
        fields, size = valuecheck.Layouts(DWARF).fields("S")
        compared, equal, diffs = valuecheck.compare(fields, size, 1, ref, rbase, port, pbase)
        self.assertEqual((compared, equal), (5, 4))  # the pointer is equal as an offset from the object
        self.assertEqual(diffs, [("c[1]", 13, "u8", 8, 9)])

    def test_event_walk(self):
        """An events: line compares only the events that the entries reach, up to a time of 900 or more."""
        fields, size = valuecheck.written("time:f32,id:u8*4,parameter:s32")

        def table(order, base, unreached_time):
            entries = struct.pack(order + "HHI", 1, 0, base + 0x20) + struct.pack(order + "HHI", 2, 0, base + 0x2C)
            events = (struct.pack(order + "f4Bi", 1.0, 0, 0, 0, 3, 7) + struct.pack(order + "f4Bi", 999.0, 0, 0, 0, 0, 0)
                      + struct.pack(order + "f4Bi", unreached_time, 0, 0, 0, 0, 0))
            return [(base, entries + bytes(0x10) + events)]

        ref = valuecheck.Mem(table(">", 0x80001000, 5.0), ">")
        port = valuecheck.Mem(table("<", 0x80002000, 6.0), "<")
        compared, equal, diffs = valuecheck.event_walk(fields, size, 2, ref, 0x80001000, port, 0x80002000)
        self.assertEqual((compared, equal, diffs), (12, 12, []))
        port = valuecheck.Mem([(0x80002000, table("<", 0x80002000, 6.0)[0][1][:0x2C] + struct.pack(">f", 999.0)
                                + bytes(20))], "<")
        compared, equal, diffs = valuecheck.event_walk(fields, size, 2, ref, 0x80001000, port, 0x80002000)
        self.assertEqual((compared, equal, len(diffs)), (12, 11, 1))

    def test_heap(self):
        # Two heaps with the same blocks: the reference's arena starts 0x470 later, both end at 0x803F5000.
        # Blocks: one from the front (tag 1, 0x20 bytes), a free one, one from the end (tag 0xFF, 0x100 bytes).
        def side(order, start):
            end = 0x803F5000
            a, b, c = start, start + 12 + 0x20, end - 12 - 0x100
            words = {a: (b, 0, 1 << 24 | 0x20), b: (c, a, c - b - 12), c: (0, b, 0xFF << 24 | 0x100)}
            ram = bytearray(0x400000)
            for addr, (nx, pv, ts) in words.items():
                struct.pack_into(order + "III", ram, addr - 0x80000000, nx, pv, ts)
            g = 0x80001000  # the globals of the heap, and a word that holds the front block's payload address
            for i, v in enumerate((end, a, b, b, b, c - b - 12, a + 12)):
                struct.pack_into(order + "I", ram, g - 0x80000000 + 4 * i, v)
            syms = {"D_800E9D10": start, "gHeapEnd": g, "gHeapFirstBlock": g + 4, "gHeapFreeHead": g + 8,
                    "gHeapFreeTail": g + 12, "gHeapLargestFree": g + 16, "gHeapLargestFreeSize": g + 20, "w": g + 24}
            mem = valuecheck.Mem([(0x80000000, bytes(ram))], order)
            h = valuecheck.Heap(mem, syms)
            h.syms = syms
            return mem, syms, h
        rmem, rsyms, rheap = side(">", 0x800EA180)
        pmem, psyms, pheap = side("<", 0x800E9D10)
        self.assertEqual(rheap.rel(0x800EA180 + 12), ("start", 12))
        self.assertEqual(rheap.rel(0x803F5000 - 0x100), ("end", -0x100))
        self.assertEqual(rheap.rel(0x28), ("abs", 0x28))
        compared, equal, diffs = valuecheck.heap_walk(0, rheap, pheap)
        self.assertEqual((compared, equal, diffs), (5 + 3 * 4, 17, []))
        fields, size = valuecheck.written("w:heap")
        self.assertEqual(valuecheck.compare(fields, size, 1, rmem, rsyms["w"], pmem, psyms["w"], rheap, pheap)[:2],
                         (1, 1))
        # Without the heap's place, the same field differs by the 0x470 of the reference's layout.
        self.assertEqual(valuecheck.compare(fields, size, 1, rmem, rsyms["w"], pmem, psyms["w"])[:2], (1, 0))
        # A block of another tag or size is a difference.
        pheap.blocks[0] = pheap.blocks[0][:3] + (2, 0x20)
        compared, equal, diffs = valuecheck.heap_walk(0, rheap, pheap)
        self.assertEqual([d[0] for d in diffs], ["block 0: tag"])

    def test_bad_dump(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "x"
            path.write_bytes(b"NOPE")
            with self.assertRaises(ValueError):
                valuecheck.port_dump(path)


if __name__ == "__main__":
    unittest.main()
