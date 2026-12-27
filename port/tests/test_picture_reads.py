#!/usr/bin/env python3
"""Each access of the software picture to the memory of the game is known (tests/picture_reads.tsv).

A redraw in RT64 play leaves out pixels that nothing reads (src/picture/redraw.h, "The clip"). That is right only if the
comment there names every read. So a new access needs a look: can it read a pixel that a redraw left out, or a color that
a task without color did not draw? Then correct the count and the reason in the table.

This test only counts names in port/src/picture: name[i], and *(name + i). It does not see a read through another
pointer, nor a memcpy from an image. The walker steps through a list with list++, and geometry.c and picture_texture.c
read through the pointer that picture.c gives them. So a change in a function that gets such a pointer needs the same
look.
"""
from collections import Counter
from pathlib import Path
import re
import tempfile
import unittest

FOLDER = Path(__file__).resolve().parents[1] / "src/picture"
TABLE = Path(__file__).with_name("picture_reads.tsv")
FIELD = r"(?:->|\.)(color8?|coverage|depth|depthDelta|target|shadow|pixels)"
IMAGE = r"\b(hiddenCoverage|gZBuffer)"
NAME = re.compile(rf"\b(port_hostPtr)\s*\(|{FIELD}\s*\[|{IMAGE}\s*\[|"
                  rf"\*\s*\(\s*\w+{FIELD}\s*[-+]|\*\s*\(\s*{IMAGE}\s*[-+]")
COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)


def reads(folder):
    """The number of each access in each file, outside the comments."""
    found = {}
    for path in folder.iterdir():
        if path.suffix in (".c", ".h"):
            text = COMMENT.sub(" ", path.read_text(errors="replace"))
            for name, count in Counter(next(filter(None, m.groups())) for m in NAME.finditer(text)).items():
                found[path.name, name] = count
    return found


def table():
    rows = [line.split("\t") for line in TABLE.read_text().splitlines() if line and not line.startswith("#")]
    return {(file, name): (int(count), reason) for file, name, count, reason in rows}


class PictureReads(unittest.TestCase):
    maxDiff = None

    def test_known(self):
        self.assertEqual(reads(FOLDER), {key: count for key, (count, _) in table().items()})

    def test_reasons(self):
        for key, (_, reason) in table().items():
            with self.subTest(key=key):
                self.assertGreater(len(reason.split()), 2)

    def test_planted(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "new.c"
            path.write_text("/* r->depth[0] port_hostPtr(w) */ // r->color[0]\nint depth[2];\n")
            self.assertEqual(reads(Path(folder)), {})
            for line, name in (("z = r->depth[i];", "depth"), ("p = port_hostPtr(w1);", "port_hostPtr"),
                               ("c = raster.color8 [i];", "color8"), ("z = gZBuffer[i];", "gZBuffer"),
                               ("b = hiddenCoverage[i];", "hiddenCoverage"),
                               ("u8 *p = &surface->pixels[4];", "pixels"), ("z = *(r->depth + 4);", "depth"),
                               ("z = * ( gZBuffer - i );", "gZBuffer")):
                path.write_text(f"/* a\ncomment */\n{line}\n")
                self.assertEqual(reads(Path(folder)), {("new.c", name): 1}, line)


if __name__ == "__main__":
    unittest.main()
