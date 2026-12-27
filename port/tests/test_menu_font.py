"""port/front/menu_font.py on a small made-up font. menu_font_test (C++) compares the real one with ImGui's."""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "front"))
import menu_font  # noqa: E402


def total(data):
    """The checksum of TrueType: the sum of the 32-bit words."""
    return sum(struct.unpack(f">{len(data) // 4}I", data)) & 0xFFFFFFFF


def make_font(tables):
    """A TrueType font with these tables, whose checksum adjustment is right."""
    out, body = struct.pack(">IHHHH", 0x10000, len(tables), 0, 0, 0), b""
    for tag, data in tables.items():
        padded = data + bytes(-len(data) % 4)
        out += struct.pack(">4sIII", tag, total(padded), 12 + 16 * len(tables) + len(body), len(data))
        body += padded
    font = bytearray(out + body)
    head = read(font)[b"head"][0]
    struct.pack_into(">I", font, head + 8, 0xB1B0AFBA - total(font) & 0xFFFFFFFF)
    return bytes(font)


def read(font):
    """{tag: (offset, checksum, bytes)}"""
    rows = [struct.unpack_from(">4sIII", font, 12 + 16 * i) for i in range(struct.unpack_from(">H", font, 4)[0])]
    return {tag: (offset, checksum, bytes(font[offset:offset + size])) for tag, checksum, offset, size in rows}


class MenuFont(unittest.TestCase):
    TABLES = {b"glyf": bytes(range(1, 90)), b"head": struct.pack(">III", 0x10000, 7, 0) + bytes(range(42)),
              b"post": bytes(range(33, 120)), b"zero": b"abcde"}

    def test_only_the_names_leave_and_the_font_adds_up(self):
        old = make_font(self.TABLES)
        self.assertEqual(total(old), 0xB1B0AFBA)
        new = menu_font.without_names(old)
        self.assertEqual(total(new), 0xB1B0AFBA)
        before, after = read(old), read(new)
        self.assertEqual(list(after), [b"glyf", b"head", b"zero"])
        for tag, (_, checksum, data) in after.items():
            plain = data if tag != b"head" else data[:8] + bytes(4) + data[12:]
            self.assertEqual(checksum, total(plain + bytes(-len(plain) % 4)), tag)
            self.assertEqual(checksum, before[tag][1])
            if tag != b"head":
                self.assertEqual(data, before[tag][2])
        self.assertEqual(after[b"head"][2][:8] + after[b"head"][2][12:],
                         before[b"head"][2][:8] + before[b"head"][2][12:])

    def test_a_font_without_names_stops(self):
        with self.assertRaisesRegex(ValueError, "no table post"):
            menu_font.without_names(menu_font.without_names(make_font(self.TABLES)))

    def test_the_compressed_font_unpacks(self):
        for data in make_font(self.TABLES), bytes(5000) + bytes(range(256)) * 30, b"ab":
            self.assertEqual(menu_font.decompress(menu_font.compress(data)), data)


if __name__ == "__main__":
    unittest.main()
