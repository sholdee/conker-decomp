#!/usr/bin/env python3
"""Each line of the game and of the port that names a framebuffer is known (tests/framebuffer_uses.tsv).

RT64 play leaves out the color of most software pictures (src/picture/need_only.h). Code that reads or writes the color
with the CPU then finds an older one. So a new line needs a look: can it run on such a picture, and does RT64 see what
it writes? Then correct the count and the reason in the table.

This test only looks for names in conker/ and port/src. It does not see a new access through a pointer with another
name that already holds the address, such as fb[0] = 0 in screen_drawMosaic, nor an address that comes from a number. It
does not read port/rt64/inproc.cpp, which gets copies of the pixels. So a change inside a function of the table needs
the same look.
"""
from pathlib import Path
import re
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
TABLE = Path(__file__).with_name("framebuffer_uses.tsv")
FOLDERS = ("conker/src", "conker/include", "port/src")
# The framebuffers, the frame copy, the pointers to them, and the routines that take such a pointer.
NAME = re.compile(r"\b(?:gFramebuffers|gameFramebuffers|gScreenCopy|framep|port_pictureHashGame|"
                  r"osViGet(?:Current|Next)Framebuffer|osViSwapBuffer|"
                  r"colourfb_drawScreenEffects|gScreenEffectDrawProcs|sight_drawLens|screen_drawMosaic|"
                  r"particle_drawGreyscaleScreen|colourfb_toGreyscale\w*|boot_clearFramebuffers|"
                  r"boot_draw(?:String|HexWord))\b|(?:->|\.)framebuffer\b")
COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)


def uses(root):
    """The number of lines in each file that name a framebuffer outside a comment."""
    found = {}
    for folder in FOLDERS:
        for path in (root / folder).rglob("*"):
            if path.suffix not in (".c", ".h", ".s") or not path.is_file():
                continue
            text = path.read_text(errors="replace")
            if not NAME.search(text):
                continue
            text = COMMENT.sub(lambda m: "\n" * m[0].count("\n"), text)
            count = sum(bool(NAME.search(line)) for line in text.splitlines())
            if count:
                found[path.relative_to(root).as_posix()] = count
    return found


def table():
    rows = [line.split("\t") for line in TABLE.read_text().splitlines() if line and not line.startswith("#")]
    return {name: (int(count), reason) for name, count, reason in rows}


class FramebufferUses(unittest.TestCase):
    maxDiff = None

    def test_known(self):
        self.assertEqual(uses(ROOT), {name: count for name, (count, _) in table().items()})

    def test_reasons(self):
        for name, (_, reason) in table().items():
            with self.subTest(name=name):
                self.assertGreater(len(reason.split()), 2)

    def test_planted(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "conker/src/new.c"
            path.parent.mkdir(parents=True)
            path.write_text("/* gFramebuffers */ // gFramebuffers\nint a;\n")
            self.assertEqual(uses(Path(folder)), {})
            for line in ("u16 *p = gFramebuffers[0];", "memcpy(p, task->framebuffer, 2);", "p = osViGetNextFramebuffer();"):
                path.write_text(f"/* a\ncomment */\n{line}\n")
                self.assertEqual(uses(Path(folder)), {"conker/src/new.c": 1}, line)


if __name__ == "__main__":
    unittest.main()
