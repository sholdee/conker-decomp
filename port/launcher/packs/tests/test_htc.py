#!/usr/bin/env python3
"""test_htc.py WORK [EMULATOR] HTC_TOOL: converts small .htc packs, good, stopped and damaged ones."""
import gzip
import itertools
import json
import math
import os
import random
import shutil
import struct
import subprocess
import sys
import time
import unittest
import zlib
from pathlib import Path

TOOL = sys.argv[2:]
WINE = len(TOOL) > 1  # A Windows program sees no link of Linux there, and no difference between .htc and .HTC.
WORK = Path(sys.argv[1]).resolve()
NAMES = """# comment
00000000000000a1 tex/1 3d list 1000000000000001 1000000000000002 + 1000000000000003
000000b1000000a2 tex/2 3d list 2000000000000001
000000b2000000a2 tex/2 3d list 2000000000000002
00000000000000a3 letter/1 2d letter 3000000000000001
00000000000000a4 tex/4 3d table 4000000000000001
00000000000000a5 tex/5 flat table 5000000000000001
"""


def smooth(w, h, alpha=lambda x, y: 255):
    return bytes(v for y in range(h) for x in range(w) for v in (x * 255 // w, y * 255 // h, 90, alpha(x, y)))


def noise(w, h):
    data = bytearray(random.Random(5).randbytes(w * h * 4))
    data[3::4] = b"\xff" * (w * h)
    return bytes(data)


def picture(old, w, h, rgba, kind=0, size=3, form=0x8058):
    return struct.pack("<QIIIHHBHI", old, w, h, form, 0x1908, 0x1401, 1, kind | size << 8, len(rgba)) + rgba


HEAD = struct.pack("<II", 0x08000000, 0x40020000)
GOOD = [picture(0xa1, 64, 32, smooth(64, 32)), picture(0xb2000000a2, 32, 32, smooth(32, 32)), picture(0xa2, 16, 16, noise(16, 16)),
        picture(0xa3, 30, 18, smooth(30, 18, lambda x, y: 255 * (x > 9))), picture(0xa4, 64, 32, smooth(64, 32)), picture(0x77, 8, 8, noise(8, 8))]


class Dds:
    def __init__(self, path):
        data = path.read_bytes()
        head = struct.unpack_from("<4s36I", data)
        self.h, self.w, self.levels, self.format, self.pixels = head[3], head[4], head[7], head[32], data[148:]
        size = 0
        for i in range(self.levels):
            w, h = max(self.w >> i, 1), max(self.h >> i, 1)
            size += (w + 3) // 4 * ((h + 3) // 4) * 16 if self.format == 98 else w * h * 4
        assert head[0] == b"DDS " and self.format in (28, 98) and size == len(self.pixels), path

    def pictures(self):
        """Each level as (width, height, RGBA), and the modes of the BC7 blocks."""
        at, modes = 0, set()
        for i in range(self.levels):
            w, h = max(self.w >> i, 1), max(self.h >> i, 1)
            if self.format == 28:
                yield w, h, self.pixels[at:at + w * h * 4], modes
                at += w * h * 4
                continue
            out = bytearray(w * h * 4)
            for y, x in itertools.product(range(0, h, 4), range(0, w, 4)):
                mode, block = bc7(self.pixels[at:at + 16])
                modes.add(mode)
                at += 16
                for k, pixel in enumerate(block):
                    if x + k % 4 < w and y + k // 4 < h:
                        to = ((y + k // 4) * w + x + k % 4) * 4
                        out[to:to + 4] = bytes(pixel)
            yield w, h, bytes(out), modes


# BC7 (Khronos Data Format): the pixels of the second part for each shape of two parts, and its anchor.
SHAPES = [
    0xcccc, 0x8888, 0xeeee, 0xecc8, 0xc880, 0xfeec, 0xfec8, 0xec80, 0xc800, 0xffec, 0xfe80, 0xe800, 0xffe8, 0xff00, 0xfff0, 0xf000,
    0xf710, 0x008e, 0x7100, 0x08ce, 0x008c, 0x7310, 0x3100, 0x8cce, 0x088c, 0x3110, 0x6666, 0x366c, 0x17e8, 0x0ff0, 0x718e, 0x399c,
    0xaaaa, 0xf0f0, 0x5a5a, 0x33cc, 0x3c3c, 0x55aa, 0x9696, 0xa55a, 0x73ce, 0x13c8, 0x324c, 0x3bdc, 0x6996, 0xc33c, 0x9966, 0x0660,
    0x0272, 0x04e4, 0x4e40, 0x2720, 0xc936, 0x936c, 0x39c6, 0x639c, 0x9336, 0x9cc6, 0x817e, 0xe718, 0xccf0, 0x0fcc, 0x7744, 0xee22]
ANCHORS = [
    15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2,
    15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6, 6, 2, 6, 8, 15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15]
# mode: parts, bits of a color end, bits of an alpha end, kind of the low bit (0 none, 1 one for each part, 2 one for each end), bits of an index
MODES = {1: (2, 6, 0, 1, 3), 3: (2, 7, 0, 2, 2), 6: (1, 7, 7, 2, 4), 7: (2, 5, 5, 2, 2)}
WEIGHTS = {n: [(i * 64 + ((1 << n) - 1) // 2) // ((1 << n) - 1) for i in range(1 << n)] for n in (2, 3, 4)}


def bc7(block):
    """The 16 pixels of a block, in the modes that the encoder uses."""
    value, at = int.from_bytes(block, "little"), 0

    def take(n):
        nonlocal at
        at += n
        return value >> (at - n) & ((1 << n) - 1)

    def wide(v, n):
        return v << (8 - n) | v >> (2 * n - 8)

    mode = 0
    while not take(1):
        mode += 1
    if mode == 5:
        turn = take(2)
        ends = [[wide(take(7), 7) for _ in range(2)] for _ in range(3)] + [[take(8) for _ in range(2)]]
        index = [[take(1 if i == 0 else 2) for i in range(16)] for _ in range(2)]
        out = []
        for i in range(16):
            pixel = [(e[0] * (64 - w) + e[1] * w + 32) >> 6 for c, e in enumerate(ends) for w in [WEIGHTS[2][index[c == 3][i]]]]
            if turn:
                pixel[3], pixel[turn - 1] = pixel[turn - 1], pixel[3]
            out.append(tuple(pixel))
        return mode, out
    parts, color, alpha, low, bits = MODES[mode]
    shape = take(6) if parts == 2 else 0
    ends = [[take(color if c < 3 else alpha) for _ in range(2 * parts)] for c in range(4 if alpha else 3)]
    lows = [take(1) for _ in range(parts if low == 1 else 2 * parts)]
    ends = [[wide(v << 1 | lows[e // 2 if low == 1 else e], (color if c < 3 else alpha) + 1) for e, v in enumerate(channel)] for c, channel in enumerate(ends)]
    ends += [[255] * 2 * parts] if not alpha else []
    out = []
    for i in range(16):
        part = SHAPES[shape] >> i & 1 if parts == 2 else 0
        w = WEIGHTS[bits][take(bits - (i == 0 or parts == 2 and i == ANCHORS[shape]))]
        out.append(tuple((c[2 * part] * (64 - w) + c[2 * part + 1] * w + 32) >> 6 for c in ends))
    return mode, out


def smaller(w, h, rgba):
    """The next level: the mean of four pixels, and the color counts as much as its alpha."""
    out = bytearray()
    for y in range(max(h // 2, 1)):
        for x in range(max(w // 2, 1)):
            four = [rgba[(min(2 * y + v, h - 1) * w + min(2 * x + u, w - 1)) * 4:][:4] for v in (0, 1) for u in (0, 1)]
            alpha = sum(p[3] for p in four)
            out += bytes(round(sum(p[c] * p[3] for p in four) / alpha) if alpha else 0 for c in range(3)) + bytes([(alpha + 2) // 4])
    return max(w // 2, 1), max(h // 2, 1), bytes(out)


def quality(a, b):
    """The difference in dB. The color counts only as much as the pixel is visible."""
    error = sum(((a[i + c] - b[i + c]) * (b[i + 3] / 255 if c < 3 else 1)) ** 2 for i in range(0, len(a), 4) for c in range(4)) / len(a)
    return 10 * math.log10(65025 / error) if error else 99


class Bits:
    """Deflate data by hand (RFC 1951), for what no compressor writes."""
    def __init__(self):
        self.value = self.n = 0

    def put(self, v, n):
        self.value |= v << self.n
        self.n += n
        return self

    def code(self, v, n):  # A code starts with its highest bit.
        return self.put(int(f"{v:0{n}b}"[::-1], 2), n)

    def fixed(self, last=1):
        return self.put(last | 1 << 1, 3)

    def literals(self, data):
        for b in data:
            self.code(*((0x30 + b, 8) if b < 144 else (0x190 + b - 144, 9)))
        return self

    def copy(self, length, distance):
        """A copy of 3 to 10 bytes."""
        self.code(length - 2, 7)
        extra = max((distance - 1).bit_length() - 2, 0)
        return self.code(2 * extra + (distance - 1 >> extra), 5).put(distance - 1 & ((1 << extra) - 1), extra)

    def end(self):
        return self.code(0, 7)

    def bytes(self):
        return self.value.to_bytes((self.n + 7) // 8, "little")


def member(deflate, content):
    return bytes([31, 139, 8, 0, 0, 0, 0, 0, 0, 3]) + deflate + struct.pack("<II", zlib.crc32(content), len(content) & 0xffffffff)


class Htc(unittest.TestCase):
    def setUp(self):
        self.work = WORK / self.id().split(".")[-1]
        shutil.rmtree(self.work, ignore_errors=True)
        self.work.mkdir(parents=True)
        (self.work / "names.txt").write_text(NAMES)

    def pack(self, content, name="Pack é", level=6):
        path = self.work / f"{name}.htc"
        path.write_bytes(gzip.compress(content, level) if level is not None else content)
        return path

    def convert(self, path, *rest, folder="packs"):
        (self.work / folder).mkdir(exist_ok=True)
        run = subprocess.run([*TOOL, path, self.work / folder, "2", self.work / "names.txt", *rest], capture_output=True, text=True, timeout=300)
        self.assertIn(run.returncode, (0, 1), run)
        self.bytes = int(run.stdout.split()[-2]) if run.returncode == 0 else 0  # for pictures at one time
        return run.stdout.strip().removesuffix(f", {self.bytes} bytes")

    def files(self, folder):
        return {p.relative_to(folder).as_posix(): p.read_bytes() for p in folder.rglob("*") if p.is_file()}

    def test_pack(self):
        for level in (0, 1, 9):
            with self.subTest(level=level):
                pack = self.pack(HEAD + b"".join(GOOD), f"level{level}", level)
                self.assertEqual(self.convert(pack), "finished: 6 pictures, 4 written, 0 kept, 1 equal, 0 twice, 1 without a texture, 0 of another kind, 7 names")
                out = self.work / f"packs/level{level}"
                self.assertEqual([p.name for p in (self.work / "packs").iterdir() if p.name.startswith(".")], [".lock"])
                listing = json.loads((out / "rt64.json").read_text())
                self.assertEqual({t["hashes"]["rt64"]: t["path"] for t in listing["textures"]}, {
                    "1000000000000001": "3d/00000000000000a1.dds", "1000000000000002": "3d/00000000000000a1.dds",
                    "1000000000000003": "3d/00000000000000a1.dds",  # a smaller size of the texture
                    "2000000000000001": "3d/00000000000000a2.dds",  # any palette
                    "2000000000000002": "3d/000000b2000000a2.dds",  # its own palette goes first
                    "3000000000000001": "2d/00000000000000a3.dds",
                    "4000000000000001": "3d/00000000000000a1.dds"})  # equal pictures have one file
                self.assertEqual({t["hashes"]["rt64"] for t in listing["textures"] if t.get("shift") == "none"}, {"3000000000000001"})
                self.assertEqual(set(self.files(out)), {"rt64.json"} | {t["path"] for t in listing["textures"]})
        flat, scene, rough = (Dds(out / p) for p in ("2d/00000000000000a3.dds", "3d/00000000000000a1.dds", "3d/00000000000000a2.dds"))
        self.assertEqual((flat.w, flat.h, flat.levels), (32, 20, 1))  # sides of a multiple of 4
        self.assertEqual((scene.w, scene.h, scene.levels, scene.format), (64, 32, 7, 98))
        self.assertEqual(rough.format, 28)  # BC7 changes noise too much
        self.assertEqual(rough.pixels[:16 * 16 * 4], noise(16, 16))

    def test_clear_pixels_take_the_color_beside_them(self):
        """A filter mixes clear pixels with visible ones, so their color must not be black or white."""
        rgba = bytearray(noise(16, 16))
        for i in range(0, len(rgba), 4):
            rgba[i:i + 4] = (0, 0, 0, 0) if i // 4 % 16 < 8 else (200, rgba[i + 1], rgba[i + 2], 255)
        self.convert(self.pack(HEAD + picture(0xa3, 16, 16, bytes(rgba)), "edge"))
        out = Dds(self.work / "packs/edge/2d/00000000000000a3.dds")
        self.assertEqual(out.format, 28)
        for i in range(0, 16 * 16 * 4, 4):
            self.assertEqual((out.pixels[i], out.pixels[i + 3]), (200, 0 if i // 4 % 16 < 8 else 255))

    def test_stop_and_go_on(self):
        many = HEAD + b"".join(GOOD) + b"".join(picture(0x1000 + i, 128, 128, noise(128, 128)) for i in range(40))
        pack = self.pack(many)
        self.assertTrue(self.convert(pack, "stop=20").startswith("stopped: "))
        self.assertFalse((self.work / "packs" / pack.stem).exists())
        self.assertTrue((self.work / "packs" / f".{pack.stem}.part").is_dir())
        again = self.convert(pack)
        self.assertTrue(again.startswith("finished: 46 pictures, "), again)
        self.convert(pack, folder="once")
        self.assertEqual(self.files(self.work / "packs" / pack.stem), self.files(self.work / "once" / pack.stem))
        self.assertEqual(self.convert(pack), "error: A pack with this name is already there.")
        self.assertFalse((self.work / "packs" / f".{pack.stem}.part").exists())  # It did not start.

    def choose(self, *packs):
        run = subprocess.run([*TOOL, "choose", self.work, self.work / "names.txt", *packs], capture_output=True, text=True, timeout=300)
        self.assertEqual(run.returncode, 0, run)
        return run.stdout.split("\n")

    def test_the_pack_that_the_player_chooses(self):
        """The folder of the packs holds the .htc files, and the menu reads the state there."""
        slow = noise(512, 512)
        many = HEAD + b"".join(GOOD) + b"".join(picture(0xa1, 512, 512, slow[i * 4:] + bytes(i * 4)) for i in range(12))
        self.pack(many, "First")
        self.pack(HEAD + b"".join(GOOD), "Second")
        self.pack(b"no pack", "Broken", None)
        self.assertEqual([s for s in self.choose("Broken") if s != "0"], ["!This is not a texture pack of the .htc kind.", "end", ""])
        self.choose("First", "-")  # none: the conversion stops
        self.assertFalse((self.work / "First").exists())
        self.assertFalse((self.work / ".converting").exists())
        self.choose("First", "+")  # the end of play: it does not wait for the whole pack
        self.assertFalse((self.work / "First").exists())
        states = self.choose("First", "Second")
        self.assertTrue((self.work / "Second/rt64.json").is_file(), states)
        self.assertFalse((self.work / "First").exists())
        self.choose("First", "First")  # once more while it runs: it goes on
        self.assertTrue((self.work / "First/rt64.json").is_file())
        self.assertEqual({p.name for p in self.work.iterdir() if p.name.startswith(".")}, {".lock"})
        self.assertEqual(self.choose("Second"), ["end", ""])  # there already
        # The same choice while the conversion runs is no second try after it fails.
        self.pack((many + many[len(HEAD):] * 4)[:-1000], "Cut")  # long enough for the second choice
        states = self.choose("Cut", "Cut")
        self.assertEqual([s[:1] for s in states[-3:]], ["!", "e", ""], states)
        self.assertEqual(states.count("0"), 1, states)

    def test_the_state_file(self):
        """The one of an earlier start goes. A file of the player with its name, or a link, stays, and the pack comes all the same."""
        first = b"Sloprano 64 converts\n"
        self.pack(b"no pack", "Broken", None)
        self.choose("Broken")
        self.assertEqual((self.work / ".converting").read_bytes(), first + b"Broken\n!This is not a texture pack of the .htc kind.")
        for i, (name, data) in enumerate(((".converting", first + b"Old\n40"), (".converting", b""), (".converting.part", first), (".converting", b"mine"), (".converting.part", b"mine"))):
            with self.subTest(name=name, data=data):
                for old in self.work.glob(".converting*"):
                    old.unlink()
                (self.work / name).write_bytes(data)
                self.pack(HEAD + b"".join(GOOD), f"P{i}")
                states = self.choose(f"P{i}")
                self.assertTrue((self.work / f"P{i}/rt64.json").is_file(), states)
                self.assertEqual([p.read_bytes() for p in self.work.glob(".converting*")], [b"mine"] if data == b"mine" else [])
        if not WINE:
            (self.work / ".converting").unlink(missing_ok=True), (self.work / ".converting.part").unlink(missing_ok=True)
            (self.work / "old").write_bytes(first)
            for name in (".converting", ".converting.part"):
                link = self.work / name
                link.symlink_to("old")
                self.pack(HEAD + b"".join(GOOD), f"Link{name}")
                self.choose(f"Link{name}")
                self.assertTrue((self.work / f"Link{name}/rt64.json").is_file())
                self.assertTrue(link.is_symlink())
                self.assertEqual((self.work / "old").read_bytes(), first)
                link.unlink()

    def test_another_pack_with_the_name_starts_again(self):
        """The files of the unfinished folder have the right names and sizes, but they come from another pack."""
        pack = self.pack(HEAD + b"".join(GOOD))
        self.convert(pack)
        packs = self.work / "packs"
        good = self.files(packs / pack.stem)
        (packs / pack.stem).rename(packs / f".{pack.stem}.part")
        (packs / f".{pack.stem}.part/state").write_text("converter 1\nnames 1\npack 1 1\n")
        for path in (packs / f".{pack.stem}.part").rglob("*.dds"):
            path.write_bytes(bytes(path.stat().st_size))
        self.assertIn(" 0 kept, ", self.convert(pack))
        self.assertEqual(self.files(packs / pack.stem), good)

    def test_flat_pictures_of_the_scene(self):
        """The table calls them flat: no smaller levels and no shift, as for text and menus."""
        self.assertEqual(self.one("flat", picture(0xa5, 32, 32, smooth(32, 32))).levels, 1)
        self.assertIn('"path": "2d/00000000000000a5.dds", "shift": "none"', (self.work / "packs/flat/rt64.json").read_text())

    def test_bad_packs(self):
        content = HEAD + b"".join(GOOD)
        packed = gzip.compress(content)
        damaged = bytearray(packed)
        damaged[len(packed) // 2] ^= 16
        wrong_sum = packed[:-8] + struct.pack("<II", zlib.crc32(content) ^ 1, len(content))
        early, htc, size = "The pack ends too early. The download is not complete.", "This is not a texture pack of the .htc kind.", "has a wrong size."
        for name, data, message in [
                ("empty", b"", htc), ("text", b"hello, this is no pack at all", htc), ("no-gzip", content, htc),
                ("zip", b"PK\3\4" + bytes(200), htc), ("other-head", gzip.compress(b"\1" + content), htc), ("only-head", gzip.compress(HEAD), "belongs to this game"),
                ("cut", packed[:len(packed) // 2], early), ("cut-end", packed[:-3], early), ("damaged", bytes(damaged), "The pack is damaged"),
                ("sum", wrong_sum, "The pack is damaged (checksum)."), ("short", gzip.compress(content[:-5]), early),
                ("in-record", gzip.compress(content + bytes(9)), early),
                ("width-0", gzip.compress(HEAD + picture(0xa1, 0, 32, b"")), size), ("wide", gzip.compress(HEAD + picture(0xa1, 8193, 1, bytes(8193 * 4))), size),
                ("few-bytes", gzip.compress(HEAD + picture(0xa1, 8, 8, bytes(8))), size), ("size-field", gzip.compress(HEAD + picture(0xa1, 8, 8, bytes(256), size=9)), size),
                ("huge", gzip.compress(HEAD + struct.pack("<QIIIHHBHI", 0xa1, 1 << 16, 1 << 16, 0x8058, 0x1908, 0x1401, 1, 0x300, 0)), size),
                ("other-game", gzip.compress(HEAD + picture(0x99, 8, 8, noise(8, 8))), "No picture of this pack belongs to this game."),
                ("other-kind", gzip.compress(HEAD + picture(0xa1, 8, 8, bytes(64), form=0x83F3)), "No picture of this pack belongs to this game.")]:
            with self.subTest(name):
                out = self.convert(self.pack(data, name, None))
                self.assertTrue(out.startswith("error: "), out)
                self.assertIn(message, out)
                self.assertFalse((self.work / "packs" / name).exists())

    def one(self, name, content, *rest):
        """Converts a pack with one picture of the texture a1 (scene) or a3 (flat)."""
        said = self.convert(self.pack(HEAD + content, name), *rest)
        self.assertTrue(said.startswith("finished: "), said)
        return next(Dds(p) for p in (self.work / "packs" / name).rglob("*.dds"))

    def test_blocks(self):
        """The colors of each block lie on two lines, one for each part of one of the 64 shapes. So the encoder needs each
        shape and each mode. A decoder of the format must then give the picture back."""
        def on(a, b, bits, k):
            w = WEIGHTS[bits][k % (1 << bits)]
            return tuple((x * (64 - w) + y * w + 32) >> 6 for x, y in zip(a, b))
        modes = set()
        for name, parts in (("eight", lambda i, k: on(*(((200, 30, 20), (80, 90, 60)), ((20, 60, 220), (30, 160, 120)))[k], 3, i * 5) + (255,)),
                            ("four", lambda i, k: on(*(((250, 11, 32), (3, 77, 90)), ((0, 91, 255), (120, 250, 13)))[k], 2, i * 7 + i // 4 * 2) + (255,)),
                            ("alpha", lambda i, k: on(*(((207, 32, 0, 97), (12, 65, 0, 243)), ((0, 81, 162, 251), (65, 178, 243, 130)))[k], 2, i * 7 + i // 4 * 2)),
                            ("apart", lambda i, k: on((40, 50, 30), (200, 190, 240), 2, i * 7) + on((255,), (20,), 2, i * 5 // 3))):
            with self.subTest(name):
                rgba = bytearray(64 * 64 * 4)
                for n, i in itertools.product(range(256), range(16)):
                    at = ((n // 16 * 4 + i // 4) * 64 + n % 16 * 4 + i % 4) * 4
                    rgba[at:at + 4] = bytes(parts(i, SHAPES[n % 64] >> i & 1))
                dds = self.one(name, picture(0xa1, 64, 64, bytes(rgba)))
                self.assertEqual(dds.format, 98)
                if name in ("four", "alpha"):  # Modes 3 and 7: the shape follows the mode. Another shape fits 32 and 36 too.
                    first = [int.from_bytes(dds.pixels[16 * n:16 * n + 2], "little") for n in range(64)]
                    self.assertEqual({n for n, v in enumerate(first) if v >> (4 if v & 15 == 8 else 8) & 63 != n} - {32, 36}, set())
                for w, h, got, used in dds.pictures():
                    if w == 64:
                        for n in range(256):
                            def of(data):
                                return b"".join(data[((n // 16 * 4 + y) * 64 + n % 16 * 4) * 4:][:16] for y in range(4))
                            self.assertGreater(quality(of(got), of(rgba)), 30, f"shape {n % 64}")
                    self.assertGreater(quality(got, rgba), 24, (w, h))
                    w, h, rgba = smaller(w, h, rgba)
                modes |= used
        self.assertEqual(modes, {1, 3, 5, 6, 7})

    def test_smaller_levels(self):
        def alpha(x, y):
            return 255 if (x - 30) ** 2 + (y - 16) ** 2 < 200 else 0 if x > 8 else 120
        rgba, w, h = smooth(64, 32, alpha), 64, 32
        for at, (gw, gh, got, _) in enumerate(self.one("round", picture(0xa1, w, h, rgba)).pictures()):
            self.assertEqual((gw, gh), (w, h))
            self.assertGreater(quality(got, rgba), 20 if at else 38, f"level {at}")  # A small level has strong steps.
            w, h, rgba = smaller(w, h, rgba)
        self.assertEqual(at, 6)

    def test_far_clear_pixels(self):
        """A clear pixel without a visible one beside it takes a color from the visible ones that are nearest."""
        rgba = bytearray(noise(32, 32))
        for i in range(32 * 32):
            rgba[4 * i:4 * i + 4] = (10, 200, rgba[4 * i], 255) if i % 32 < 3 else (0, 0, 0, 0)
        _, _, got, _ = next(self.one("far", picture(0xa3, 32, 32, bytes(rgba))).pictures())
        for i in range(32 * 32):
            if i % 32 >= 3:
                self.assertLess(max(abs(got[4 * i] - 10), abs(got[4 * i + 1] - 200), got[4 * i + 3]), 9, i)

    def test_the_first_of_two_with_one_name_counts(self):
        for first, second in ((64, 128), (128, 64)):
            name = f"twice{first}"
            pack = self.pack(HEAD + b"".join(picture(0xa1, n, n, noise(n, n)) for n in (first, second) * 4), name)
            for _ in range(5):
                shutil.rmtree(self.work / "packs", ignore_errors=True)
                self.assertEqual(self.convert(pack), "finished: 8 pictures, 1 written, 0 kept, 0 equal, 7 twice, 0 without a texture, 0 of another kind, 3 names")
                self.assertEqual(Dds(self.work / "packs" / name / "3d/00000000000000a1.dds").w, first)

    def many(self, name, n, side):
        """A pack with n pictures of noise, each with its own texture."""
        with (self.work / "names.txt").open("a") as f:
            f.writelines(f"{0x1000 + i:016x} tex/{i} 3d list {0x5000000000000000 + i:016x}\n" for i in range(n))
        rows = noise(side, side)
        return self.pack(HEAD + b"".join(picture(0x1000 + i, side, side, struct.pack("<I", i) + rows[4:]) for i in range(n)), name, 1)

    def test_stop_ends_the_work_that_waits(self):
        pack = self.many("queue", 40, 256)
        said = self.convert(pack, "stop=10")
        self.assertTrue(said.startswith("stopped: "), said)
        self.assertLess(int(said.split(", ")[1].split()[0]), 20, said)
        self.assertTrue(self.convert(pack).startswith("finished: 40 pictures, "))

    def test_stop_in_the_middle_of_a_picture(self):
        pack = self.pack(HEAD + picture(0xa3, 4096, 2048, noise(4096, 2048)), "large", 0)
        start = time.monotonic()
        self.assertTrue(self.convert(pack, "late=700").startswith("stopped: "))
        self.assertEqual([p for p in (self.work / "packs/.large.part").rglob("*") if p.suffix != "" and p.is_file()], [], time.monotonic() - start)

    def test_memory(self):
        """The bytes for all pictures at one time stay below the limit. One picture that needs more is alone."""
        pack = self.many("memory", 24, 256)
        self.convert(pack, "memory=4000000")
        self.assertGreater(self.bytes, 1000000)
        self.assertLessEqual(self.bytes, 4000000)
        self.convert(pack, "memory=1000", folder="alone")
        self.assertEqual(self.bytes, 256 * 256 * 4 * 5 // 4 + 148 + sum(4 << 2 * i for i in range(9)))

    def test_a_very_large_picture(self):
        """8192 x 8192, with colors in one corner. Only this size needs so much memory: 660 MiB."""
        packed = zlib.compressobj(1, zlib.DEFLATED, 31)
        path = self.work / "largest.htc"
        with path.open("wb") as f:
            f.write(packed.compress(HEAD + struct.pack("<QIIIHHBHI", 0xa1, 8192, 8192, 0x8058, 0x1908, 0x1401, 1, 0x300, 8192 * 8192 * 4)))
            corner = noise(64, 64)
            for y in range(8192):
                row = corner[y * 256:(y + 1) * 256] if y < 64 else b"\x20\x40\x60\xff" * 64
                f.write(packed.compress(row + b"\x20\x40\x60\xff" * 4096 + bytes(4 * 4032)))
            f.write(packed.flush())
        self.assertTrue(self.convert(path).startswith("finished: 1 pictures, 1 written, "))
        self.assertLess(self.bytes, 662 << 20)
        dds = Dds(self.work / "packs/largest/3d/00000000000000a1.dds")
        self.assertEqual((dds.w, dds.h, dds.levels, dds.format), (8192, 8192, 14, 98))

    def test_limits(self):
        pack = self.pack(HEAD + b"".join(GOOD), "limits")
        size = len(HEAD + b"".join(GOOD))
        self.assertEqual(self.convert(pack, f"unpacked={size - 1}"), "error: The pack is larger than allowed.")
        self.assertRegex(self.convert(pack, "disk=1000000"), "^error: There is not enough free disk space. The pack needs 64 MB, and 0 MB are free.$")
        self.assertTrue(self.convert(pack, f"unpacked={size}", f"disk={65 << 20}").startswith("finished: "))

    def test_a_file_that_cannot_be_written(self):
        """An error of a thread ends the conversion. The finished pictures stay, and the next call goes on."""
        pack = self.many("write", 8, 64)
        self.assertIn("free disk space", self.convert(pack, "disk=0"))
        block = self.work / "packs/.write.part/3d/0000000000001007.dds.part"
        (block / "x").mkdir(parents=True)
        self.assertEqual(self.convert(pack), "error: The converted pack cannot be written. Is the disk full?")
        self.assertFalse((self.work / "packs/write").exists())
        self.assertTrue((self.work / "packs/.write.part/state").exists())
        shutil.rmtree(block)
        again = self.convert(pack)
        self.assertTrue(again.startswith("finished: 8 pictures, "), again)
        self.assertGreater(int(again.split(", ")[2].split()[0]), 0, again)

    def test_the_last_rename_fails(self):
        """The work of all threads must not be lost: the next call takes every picture again."""
        packs = self.work / "packs"
        cases = {"there": "error: A pack with this name is already there."}
        if not WINE and os.geteuid():  # Root writes into a locked folder too.
            cases["locked"] = "error: The pack cannot be converted: Permission denied."
        for name, message in cases.items():
            pack = self.many(name, 6, 1024)
            packs.mkdir(exist_ok=True)
            run = subprocess.Popen([*TOOL, pack, packs, "2", self.work / "names.txt"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
            while run.poll() is None and not (packs / f".{name}.part/state").exists():
                time.sleep(0.001)
            if name == "there":
                (packs / name).mkdir()  # Linux would rename the pack over an empty folder.
            else:
                packs.chmod(0o500)
            said = run.communicate(timeout=300)[0].strip()
            packs.chmod(0o700)
            self.assertEqual(said, message)
            if name == "there":
                (packs / name).rmdir()
            self.assertTrue(self.convert(pack).startswith("finished: 6 pictures, 0 written, 6 kept, "))
            self.assertFalse((packs / name / "state").exists())

    def test_two_at_once(self):
        pack = self.many("both", 60, 128)
        (self.work / "packs").mkdir()
        run = [subprocess.Popen([*TOOL, pack, self.work / "packs", "1", self.work / "names.txt"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True) for _ in range(2)]
        said = sorted(r.communicate(timeout=300)[0].strip() for r in run)
        self.assertIn(said[0], ("error: Another Sloprano 64 converts a texture pack now. Try again when it is done.", "error: A pack with this name is already there."))
        self.assertTrue(said[1].startswith("finished: 60 pictures, 60 written, "), said)

    def clear(self, folder, *keep):
        """Returns the names that went, and makes sure that the rest is as before."""
        def all_of():
            return {p.relative_to(folder).as_posix(): os.readlink(p) if p.is_symlink() else p.read_bytes() if p.is_file() else None for p in folder.rglob("*")}
        before = all_of()
        self.assertEqual(subprocess.run([*TOOL, "clear", folder, *keep], timeout=60).returncode, 0)
        after = all_of()
        after.pop(".lock", None), before.pop(".lock", None)
        gone = {name.split("/")[0] for name in before.keys() - after.keys()}
        self.assertEqual({k: v for k, v in before.items() if k.split("/")[0] not in gone}, after)
        return gone

    def stopped(self, name, folder="packs"):
        pack = self.many(name, 12, 256)
        self.assertTrue(self.convert(pack, "stop=1", folder=folder).startswith("stopped: "))
        self.assertIn(b"converter ", (self.work / folder / f".{name}.part/state").read_bytes())
        return pack

    def test_unfinished_folders(self):
        """The folder of a bad pack goes at once. clear deletes the others, but not that of the chosen pack."""
        packs = self.work / "packs"
        bad = self.pack(HEAD + b"".join(GOOD) + bytes(9), "bad")
        self.assertTrue(self.convert(bad).startswith("error: The pack ends too early."))
        self.assertEqual([p.name for p in packs.iterdir()], [".lock"])
        self.stopped("gone").unlink()
        self.stopped("done"), (packs / "done").mkdir()
        self.stopped("wait"), self.stopped("a.b")  # their packs are in another folder
        upper = self.stopped("upper")
        upper = upper.rename(upper.with_suffix(".HTC"))
        gone = {".gone.part", ".done.part"} | (set() if WINE else {".upper.part"})  # the state names upper.htc
        self.assertEqual(self.clear(packs), gone)
        self.assertTrue(self.convert(upper, "stop=1").startswith("stopped: "))
        self.assertEqual({p.name for p in packs.iterdir()}, {".wait.part", ".a.b.part", ".upper.part", "done", ".lock"})
        for name in (".empty.part/3d", ".begun.part/2d", "own.part"):
            (packs / name).mkdir(parents=True)
        (packs / ".begun.part/state.part").write_bytes(b"")
        self.assertEqual(self.clear(packs), {".empty.part", ".begun.part"})
        self.stopped("third")
        (packs / ".player.part").mkdir()
        (packs / ".player.part/photo.png").write_text("x")
        self.assertEqual(self.clear(packs, "wait"), {".a.b.part", ".upper.part", ".third.part"})
        self.assertEqual(self.clear(packs, ""), {".wait.part"})
        self.stopped("gone").unlink()
        self.assertEqual(self.clear(packs, "gone"), {".gone.part"})  # no call goes on with it

    def test_files_of_the_player(self):
        """Nothing goes that the converter did not write, although it has the name of a work folder."""
        packs = self.work / "packs"
        packs.mkdir()
        made = self.stopped("mine")
        (packs / ".mine.part").rename(packs / "made")
        made.unlink()  # so clear can delete each copy of the folder
        own = self.work / "own"
        shutil.copytree(packs / "made", own)

        def copy(name):
            shutil.copytree(packs / "made", packs / name)
            return packs / name
        copy(".photo.part").joinpath("photo.png").write_text("x")
        copy(".inside.part").joinpath("3d/photo.dds").write_text("x")
        copy(".deep.part").joinpath("2d/00000000000000a1.dds").mkdir()
        copy(".other.part").joinpath("state").write_text("my converter ")
        copy(".stateless.part").joinpath("state").unlink()
        if not WINE:
            shutil.rmtree(copy(".kind.part") / "3d")
            (packs / ".kind.part/3d").symlink_to(own / "3d", target_is_directory=True)
            copy(".target.part").joinpath("state").unlink()
            (packs / ".target.part/state").symlink_to(own / "state")
            (packs / ".link.part").symlink_to(own, target_is_directory=True)
        (packs / ".player.part").mkdir()
        (packs / ".player.part/photo.png").write_text("x")
        (packs / ".player.zip.part").write_text("converter ")
        odd = self.pack(HEAD + b"".join(GOOD), ".odd.part")
        self.assertTrue(self.convert(odd).startswith("finished: "))
        self.assertEqual(self.clear(packs), set())
        copy(".clean.part")
        self.assertEqual(self.clear(packs), {".clean.part"})
        before = self.files(packs)
        for name in ("photo", "inside", "deep", "other", "stateless", "player", "player.zip", "odd", *([] if WINE else ["kind", "target", "link"])):
            for data in (HEAD + b"".join(GOOD), HEAD + GOOD[0][:-9], b"no pack"):
                said = self.convert(self.pack(data, name, None if data == b"no pack" else 6))
                foreign = f"error: An unfinished conversion is in the way. Give .{name}.part in the folder of the packs another name, then try again."
                self.assertEqual(said, "error: This is not a texture pack of the .htc kind." if data == b"no pack" else foreign)
        self.assertEqual({**self.files(packs), ".lock": b""}, {**before, ".lock": b""})
        self.assertEqual(set(self.files(own)), {k.removeprefix("made/") for k in before if k.startswith("made/")})

    def test_a_file_that_comes_during_the_work(self):
        pack = self.stopped("late")
        (self.work / "packs/.late.part/3d/photo.png").write_text("x")
        self.assertTrue(self.convert(pack).startswith("finished: "))
        self.assertEqual((self.work / "packs/late/3d/photo.png").read_text(), "x")

    @unittest.skipIf(WINE, "no links")
    def test_links_in_the_folder(self):
        """The work goes on only if it writes through no link and replaces none."""
        mine = self.work / "mine"
        mine.write_text("x")
        for name in ("state.part", "rt64.json", "3d/0000000000001005.dds", "3d/0000000000001005.dds.part"):
            with self.subTest(name=name):
                pack = self.stopped("links")
                link = self.work / "packs/.links.part" / name
                link.unlink(missing_ok=True)
                link.symlink_to(mine)
                self.assertTrue(self.convert(pack).startswith("error: An unfinished conversion is in the way. Give .links.part "))
                self.assertTrue(link.is_symlink())
                self.assertEqual(mine.read_text(), "x")
                shutil.rmtree(self.work / "packs/.links.part")

    def test_the_lock_file_cannot_be_opened(self):
        (self.work / "packs/.lock").mkdir(parents=True)
        self.assertEqual(self.convert(self.pack(HEAD + b"".join(GOOD))),
                         "error: The file .lock in the folder of the packs cannot be opened. Can you write to this folder?")

    def test_deflate(self):
        """Blocks that no compressor writes, and data in several parts."""
        head = HEAD + struct.pack("<QIIIHHBHI", 0xa1, 128, 128, 0x8058, 0x1908, 0x1401, 1, 0x300, 65536)
        rows = noise(128, 64)
        far = head + rows + rows  # copies from exactly 32768 bytes before, the longest distance
        block = Bits().fixed().literals(head + rows)
        for _ in range(32768 // 8):
            block.copy(8, 32768)
        good = {"far": member(block.end().bytes(), far),
                "stored": member(b"".join(bytes([i == 2]) + struct.pack("<HH", len(d), len(d) ^ 65535) + d
                                          for i, d in enumerate((far[:30000], b"", far[30000:]))), far),
                "members": gzip.compress(far[:20]) + gzip.compress(b"") + gzip.compress(far[20:40000], 0) + gzip.compress(far[40000:])}
        said = {name: self.convert(self.pack(data, name, None)) for name, data in good.items()}
        self.assertEqual(set(said.values()), {"finished: 1 pictures, 1 written, 0 kept, 0 equal, 0 twice, 0 without a texture, 0 of another kind, 3 names"}, said)
        self.assertEqual({Dds(self.work / f"packs/{name}/3d/00000000000000a1.dds").pixels[:65536] for name in good}, {far[len(head):]})
        content = HEAD + b"".join(GOOD)
        stored = b"\1" + struct.pack("<HH", len(HEAD), len(HEAD)) + HEAD
        before = Bits().fixed().literals(HEAD)
        packed = gzip.compress(content)
        for name, data, message in [
                ("stored-size", member(stored, HEAD), "The pack is damaged (stored block)."),
                ("before-start", member(Bits().fixed().literals(HEAD).copy(3, 9).end().bytes(), HEAD + b"\0\0\0"), "The pack is damaged (distance)."),
                ("before-member", gzip.compress(content) + member(Bits().fixed().copy(3, 1).end().bytes(), b"\0\0\0"), "The pack is damaged (distance)."),
                ("at-start", member(before.copy(3, 8).end().bytes(), HEAD + HEAD[:3]), "The pack ends too early. The download is not complete."),
                ("length", packed[:-4] + struct.pack("<I", len(content) + 1), "The pack is damaged (checksum)."),
                ("sum", packed[:-8] + struct.pack("<II", zlib.crc32(content) ^ 1, len(content)), "The pack is damaged (checksum)."),
                ("rest", packed + b"more bytes", "The pack is damaged (bytes after its end)."),
                ("other-kind-size", gzip.compress(HEAD + struct.pack("<QIIIHHBHI", 0xa1, 8, 8, 0x83F3, 0x1908, 0x1401, 1, 0x300, 0xFFFFFFFF)),
                 "The pack is damaged: picture 1 has a wrong size.")]:
            with self.subTest(name):
                self.assertEqual(self.convert(self.pack(data, name, None)), "error: " + message)

    def test_many_empty_blocks(self):
        """8 MB of empty blocks: about 6 million. They must not take long, and a stop ends them."""
        five = Bits()
        for _ in range(4):
            five.fixed(0).end()
        content = HEAD + b"".join(GOOD)
        pack = self.pack(member(five.bytes() * ((8 << 20) // 5) + zlib.compress(content)[2:-4], content), "empty", None)
        start = time.monotonic()
        self.assertTrue(self.convert(pack).startswith("finished: "))
        self.assertLess(time.monotonic() - start, 10)
        pack = self.pack(member(five.bytes() * ((40 << 20) // 5) + b"\3\0", b""), "endless", None)
        self.assertTrue(self.convert(pack, "late=50").startswith("stopped: "))

    def test_the_table_of_the_program(self):
        """The first name of the real table: the program holds all of it."""
        rows = [r for r in (Path(__file__).resolve().parents[3] / "textures/names.txt").read_text().splitlines() if not r.startswith("#")]
        for row in (rows[0], rows[-1]):
            (self.work / "names.txt").write_text(row)
            content = HEAD + picture(int(row.split()[0], 16), 8, 8, noise(8, 8))
            own = self.convert(self.pack(content, "own" + row.split()[0]))
            run = subprocess.run([*TOOL, self.pack(content, "real" + row.split()[0]), self.work / "packs", "1"], capture_output=True, text=True, timeout=300)
            self.assertEqual(run.stdout.strip(), f"{own}, {self.bytes} bytes")


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
