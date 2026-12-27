#!/usr/bin/env python3
"""Write the font of the menu as a C++ source: the built-in font of Dear ImGui without its table of glyph names.

    port/front/menu_font.py IMGUI_DRAW_CPP OUT

menu_font.cmake runs it in the builds of the presenter and of RT64, each with the imgui_draw.cpp of its own pinned
Dear ImGui. menu_font.cpp gives the font to ImGui. The font is ProggyClean.ttf (MIT,
port/package/licenses/ProggyClean.txt). Its table `post` gives a name to each glyph, and ImGui never reads it. A part
of that table is a plain count (0x21, 0x22, 0x23...), and such a count is also in the game's data, so the check of the
packages (port/package/romequal.py) stopped on it. All other tables stay, so the menu keeps the
same pixels: tests/menu_font_test.cpp compares them with the built-in font.
"""
import re
import struct
import sys
import zlib

NAME = "proggy_clean_ttf_compressed_data"
MAGIC = 0x57BC0000  # the format of stb_compress, which ImGui reads (AddFontFromMemoryCompressedTTF)


def decompress(data):
    """The bytes of an stb_compress stream."""
    def number(at, size):
        return int.from_bytes(data[at:at + size], "big")
    if number(0, 4) != MAGIC or number(4, 4):
        raise ValueError("not an stb_compress stream")
    out, at = bytearray(), 16

    def copy(distance, size):
        for _ in range(size):
            out.append(out[-distance])
    while True:
        code = data[at]
        if code >= 0x80:
            copy(data[at + 1] + 1, code - 0x7F)
            at += 2
        elif code >= 0x40:
            copy(number(at, 2) - 0x3FFF, data[at + 2] + 1)
            at += 3
        elif code >= 0x20:
            out += data[at + 1:at + code - 0x1E]
            at += code - 0x1E
        elif code >= 0x18:
            copy(number(at, 3) - 0x17FFFF, data[at + 3] + 1)
            at += 4
        elif code >= 0x10:
            copy(number(at, 3) - 0xFFFFF, number(at + 3, 2) + 1)
            at += 5
        elif code >= 0x08:
            size = number(at, 2) - 0x7FF
            out += data[at + 2:at + 2 + size]
            at += 2 + size
        elif code == 0x05 and data[at + 1] == 0xFA:
            break
        else:
            raise ValueError(f"code {code:#x} at {at:#x} is not one that this script reads")
    if len(out) != number(8, 4) or zlib.adler32(out) != number(at + 2, 4):
        raise ValueError("the length or the checksum is wrong")
    return bytes(out)


def compress(data):
    """An stb_compress stream of data: the longest copy at each place, by the last places of each 3 bytes."""
    out, literal, places, at = bytearray(struct.pack(">IIII", MAGIC, 0, len(data), 0)), bytearray(), {}, 0

    def flush():
        for start in range(0, len(literal), 2048):
            part = literal[start:start + 2048]
            out.extend([0x1F + len(part)] if len(part) <= 32 else struct.pack(">H", 0x7FF + len(part)))
            out.extend(part)
        literal.clear()
    while at < len(data):
        size, distance = 0, 0
        for place in reversed(places.get(data[at:at + 3], [])[-256:]):
            if at - place > 0x4000:
                break
            n = 0
            while n < 256 and at + n < len(data) and data[place + n] == data[at + n]:
                n += 1
            if n > size:
                size, distance = n, at - place
        if size >= 4 or (size == 3 and distance <= 256):
            flush()
            if distance <= 256 and size <= 128:
                out += bytes([0x7F + size, distance - 1])
            else:
                out += struct.pack(">HB", 0x3FFF + distance, size - 1)
        else:
            size = 1
            literal.append(data[at])
        for i in range(at, at + size):
            places.setdefault(data[i:i + 3], []).append(i)
        at += size
    flush()
    return bytes(out + b"\x05\xfa" + struct.pack(">I", zlib.adler32(data)))


def without_names(font):
    """The TrueType font without its table `post`. The table `head` holds a number that makes the 32-bit words of the
    whole font add up to 0xB1B0AFBA, so it changes too. (The checksum of `head` itself counts that number as 0.)"""
    count = struct.unpack_from(">H", font, 4)[0]
    tables = [struct.unpack_from(">4sIII", font, 12 + 16 * i) for i in range(count)]
    keep = [table for table in tables if table[0] != b"post"]
    if len(keep) != count - 1:
        raise ValueError("the font has no table post")
    power = len(keep).bit_length() - 1
    out = font[:4] + struct.pack(">HHHH", len(keep), 16 << power, power, 16 * len(keep) - (16 << power))
    body = b""
    for tag, checksum, offset, size in keep:
        out += struct.pack(">4sIII", tag, checksum, 12 + 16 * len(keep) + len(body), size)
        if tag == b"head":
            adjustment = 12 + 16 * len(keep) + len(body) + 8
        body += font[offset:offset + size] + bytes(-size % 4)
    out = bytearray(out + body)
    struct.pack_into(">I", out, adjustment, 0)
    words = struct.unpack(f">{len(out) // 4}I", out)
    struct.pack_into(">I", out, adjustment, (0xB1B0AFBA - sum(words)) & 0xFFFFFFFF)
    return bytes(out)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__.split("\n\n")[1].strip())
    with open(sys.argv[1], encoding="utf-8") as source:
        array = re.search(rf"{NAME}\[\d+\]\s*=\s*\{{([\d,\s]+)\}}", source.read())
    if not array:
        sys.exit(f"{sys.argv[1]} has no {NAME}")
    font = without_names(decompress(bytes(int(n) for n in array[1].split(",") if n.strip())))
    data = compress(font)
    if decompress(data) != font:
        sys.exit("the new font does not unpack to the same bytes")
    numbers = ",".join(map(str, data))
    with open(sys.argv[2], "w", encoding="utf-8") as out:
        out.write("// Made by port/front/menu_font.py: ProggyClean.ttf by Tristan Grimmer (MIT) without its table "
                  "post.\n"
                  f"extern const unsigned char menuFont[] = {{{numbers}}};\n"
                  "extern const int menuFontSize = sizeof(menuFont);\n")


if __name__ == "__main__":
    main()
